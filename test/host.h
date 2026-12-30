// Small invisible music program for tests and the demonstration
#pragma once
#include <windows.h>
#include <ole2.h>
#include <shellapi.h>
#include <cstdio>
#include <cstring>
#include <string>
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "../src/key.h"
#include "humming.h"

using namespace Steinberg;
using namespace Steinberg::Vst;

static int failures = 0;
static void check(bool ok, const char* t) { printf("%s %s\n", ok ? "ok    " : "WRONG", t); if (!ok) ++failures; }

// Intercepts the drag: checks the package without using the mouse or the screen
static std::vector<unsigned char> dragged;
static HRESULT WINAPI catchDrag(IDataObject* d, IDropSource* q, DWORD allowed, DWORD* w) {
    FORMATETC f{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM m{};
    if (!q || !(allowed & DROPEFFECT_COPY) || d->QueryGetData(&f) != S_OK || d->GetData(&f, &m) != S_OK) return E_FAIL;
    wchar_t p[MAX_PATH] = L"";
    if (DragQueryFileW((HDROP)m.hGlobal, 0xffffffff, nullptr, 0) == 1) DragQueryFileW((HDROP)m.hGlobal, 0, p, MAX_PATH);
    printf("       Dragged file: %ls\n", p);
    if (FILE* x = _wfopen(p, L"rb")) { unsigned char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, x))) dragged.insert(dragged.end(), b, b + n); fclose(x); }
    ReleaseStgMedium(&m);
    *w = DROPEFFECT_COPY;
    return DRAGDROP_S_DROP;
}
static bool redirect(HMODULE dll, const char* name, void* fresh) {
    auto* b = (BYTE*)dll;
    auto* nt = (IMAGE_NT_HEADERS*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
    auto* i = (IMAGE_IMPORT_DESCRIPTOR*)(b + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    for (; i->Name; ++i) {
        auto* o = (IMAGE_THUNK_DATA*)(b + i->OriginalFirstThunk);
        auto* t = (IMAGE_THUNK_DATA*)(b + i->FirstThunk);
        for (; o->u1.AddressOfData; ++o, ++t) {
            if (IMAGE_SNAP_BY_ORDINAL(o->u1.Ordinal) || strcmp(((IMAGE_IMPORT_BY_NAME*)(b + o->u1.AddressOfData))->Name, name)) continue;
            DWORD previous;
            VirtualProtect(&t->u1.Function, 8, PAGE_READWRITE, &previous);
            t->u1.Function = (ULONGLONG)fresh;
            VirtualProtect(&t->u1.Function, 8, previous, &previous);
            return true;
        }
    }
    return false;
}

static IAudioProcessor* ap;
static ProcessContext context{};
static constexpr int BL = 512;
static std::vector<float> el(BL), er(BL), al(BL), ar(BL);

// Recorded notes from the note output
struct SentNote { bool on; int tone; double position; };
static std::vector<SentNote> sent;
static double samples = 0;
static bool withNotes = true;

static float block(const float* q, int n) {
    for (int i = 0; i < BL; ++i) el[i] = q && i < n ? q[i] : 0, er[i] = 0;   // microphone only on the left, as with many audio interfaces
    float* e[2] = {el.data(), er.data()}; float* a[2] = {al.data(), ar.data()};
    AudioBusBuffers in{}, out{};
    in.numChannels = out.numChannels = 2;
    in.channelBuffers32 = e; out.channelBuffers32 = a;
    ProcessData d{};
    d.processMode = kRealtime; d.symbolicSampleSize = kSample32; d.numSamples = BL;
    d.numInputs = d.numOutputs = 1; d.inputs = &in; d.outputs = &out; d.processContext = &context;
    static EventList list(256);
    list.clear();
    if (withNotes) d.outputEvents = &list;
    ap->process(d);
    for (int i = 0; i < list.getEventCount(); ++i) {
        Event e{};
        list.getEvent(i, e);
        if (e.type == Event::kNoteOnEvent) sent.push_back({true, e.noteOn.pitch, samples + e.sampleOffset});
        else if (e.type == Event::kNoteOffEvent) sent.push_back({false, e.noteOff.pitch, samples + e.sampleOffset});
    }
    samples += BL;
    context.projectTimeSamples += BL;
    float s = 0;
    for (float w : al) s = std::max(s, std::abs(w));
    return s;
}
static void waitFor(int ms) {
    const ULONGLONG until = GetTickCount64() + ms;
    MSG m;
    do { while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m); Sleep(5); } while (GetTickCount64() < until);
}
static void click(HWND h, float x, float y) {
    RECT r; GetClientRect(h, &r);
    const LPARAM l = MAKELPARAM((int)(x * r.right / 1000), (int)(y * r.bottom / 720));
    SendMessageW(h, WM_LBUTTONDOWN, MK_LBUTTON, l);
    SendMessageW(h, WM_LBUTTONUP, 0, l);
}
static void picture(HWND h, const std::wstring& path) {
    RECT r; GetClientRect(h, &r);
    BITMAPINFO b{};
    b.bmiHeader = {sizeof(BITMAPINFOHEADER), r.right, r.bottom, 1, 32, BI_RGB};
    void* p = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bm = CreateDIBSection(dc, &b, DIB_RGB_COLORS, &p, nullptr, 0);
    HGDIOBJ previous = SelectObject(dc, bm);
    SendMessageW(h, WM_PRINTCLIENT, (WPARAM)dc, PRF_CLIENT);
    GdiFlush();
    BITMAPFILEHEADER k{0x4D42, (DWORD)(54 + 4 * r.right * r.bottom), 0, 0, 54};
    if (FILE* f = _wfopen(path.c_str(), L"wb")) {
        fwrite(&k, 1, sizeof k, f); fwrite(&b.bmiHeader, 1, 40, f); fwrite(p, 4, r.right * r.bottom, f); fclose(f);
    }
    SelectObject(dc, previous); DeleteObject(bm); DeleteDC(dc);
}
struct SavedState { double tempo = 0, offset = 0; unsigned wasRunning = 0; std::vector<Note> notes; int64 extent = 0; int key = 0; unsigned custom = 0; };
static SavedState readState(IComponent* k, MemoryStream* s) {
    SavedState g;
    k->getState(s);
    s->seek(0, IBStream::kIBSeekEnd, &g.extent);
    const char* p = s->getData();
    auto fetch = [&](auto& w) { memcpy(&w, p, sizeof w); p += sizeof w; };
    unsigned marker, nn, nk; int z, ne; double lengthRead, tuneRead;
    fetch(marker); fetch(g.tempo); fetch(g.offset); fetch(g.wasRunning); fetch(z); fetch(ne); fetch(lengthRead); fetch(tuneRead); fetch(nn); fetch(nk);
    for (unsigned i = 0; i < nn; ++i) { Note n; int h, st; fetch(n.start); fetch(n.finish); fetch(h); fetch(st); n.noteNumber = h; n.strength = st; g.notes.push_back(n); }
    p += 4 * nk;
    fetch(g.key); fetch(g.custom);
    s->seek(0, IBStream::kIBSeekSet, nullptr);
    return g;
}

