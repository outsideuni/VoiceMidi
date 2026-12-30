#include "window.h"
#include <windowsx.h>
#include <ole2.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <algorithm>
#include <cmath>
#include <cwchar>

using namespace Steinberg;
extern void* moduleHandle;

namespace {
constexpr float B = 1000, H = 720;
constexpr float BX = 104, BY = 76, BB = 794, BH = 376;      // note field in the display
constexpr float DX = 500, DY = 578, LX = 368, RX = 632;     // record button, Live, Listen
constexpr UINT_PTR kClock = 1;
const wchar_t* const kClassName = L"VoiceMidiWindow";

D2D1_COLOR_F colorOf(uint32_t rgb, float a = 1) {
    return {((rgb >> 16) & 255) / 255.f, ((rgb >> 8) & 255) / 255.f, (rgb & 255) / 255.f, a};
}
const D2D1_COLOR_F cGlass = colorOf(0x08080A), cStage = colorOf(0x08080A), cRow = colorOf(0x151518), cText = colorOf(0xF4EFED),
                   cQuiet = colorOf(0xA9A4A8), cOff = colorOf(0x6A666C), cRed = colorOf(0xFF2A24), cLightRed = colorOf(0xFF5F52),
                   cInk = colorOf(0x240000), cWarn = colorOf(0xFFC46B);

constexpr D2D1_RECT_F kGlass{24, 64, 908, 462}, kMeterGlass{918, 64, 976, 462};
constexpr D2D1_RECT_F kKeyPlate{24, 474, 306, 704}, kCenterPlate{316, 474, 684, 704}, kNotesPlate{694, 474, 976, 704};
constexpr D2D1_RECT_F kDragField{714, 510, 956, 624}, kSave{714, 640, 956, 678}, kOctave{47, 564, 283, 624};
constexpr D2D1_RECT_F kButtons[] = {{420, 488, 580, 676}, {322, 534, 414, 652}, {586, 534, 678, 652}, kDragField, kSave};
constexpr float HEADER = 22;                                   // bar numbers above the notes
constexpr D2D1_RECT_F kKeyField{44, 510, 286, 550}, kFindKey{44, 640, 286, 678};
constexpr D2D1_RECT_F kKeyPanel{104, 222, 804, 448}, kFinderPanel{104, 202, 804, 448};
constexpr D2D1_RECT_F kSongButton{472, 332, 644, 368}, kTestButton{714, 404, 884, 438};
constexpr float LIVE_FOOTER = 62;                               // hint strip below the live notes

struct PaintBrush {
    ID2D1SolidColorBrush* p = nullptr;
    PaintBrush(ID2D1RenderTarget* z, D2D1_COLOR_F c) { z->CreateSolidColorBrush(c, &p); }
    ~PaintBrush() { if (p) p->Release(); }
    operator ID2D1Brush*() const { return p; }
};
template <class T> void available(T*& p) { if (p) p->Release(), p = nullptr; }
D2D1_RECT_F box(float x, float y, float b, float h) { return {x, y, x + b, y + h}; }
bool black(int m) { const int k = m % 12; return k == 1 || k == 3 || k == 6 || k == 8 || k == 10; }
std::wstring widen(const std::string& s) { return {s.begin(), s.end()}; }

D2D1_RECT_F keyBox(int key) {
    if (key == kKeyOff) return box(kKeyPanel.left + 16, kKeyPanel.top + 16, 84, 36);
    if (key == kKeyCustom) return box(kKeyPanel.left + 108, kKeyPanel.top + 16, 84, 36);
    const int k = key - 1;
    return box(kKeyPanel.left + 74 + (k % 12) * 51, kKeyPanel.top + 76 + (k / 12) * 54, 47, 46);
}
D2D1_RECT_F suggestionBox(bool song, int i) { return box(kFinderPanel.left + (song ? 368 : 20) + i * 104, kFinderPanel.top + 62, 98, 36); }
// Keys of the small keyboard, 0 = C
D2D1_RECT_F pianoKeyBox(int t) {
    const float b = (kOctave.right - kOctave.left) / 7;
    static constexpr float kPlace[] = {0, .68f, 1, 1.75f, 2, 3, 3.65f, 4, 4.71f, 5, 5.77f, 6};
    const float x = kOctave.left + kPlace[t] * b;
    if (black(t)) return {x, kOctave.top, x + b * .58f, kOctave.top + 36};
    return {x + 0.8f, kOctave.top, x + b - 0.8f, kOctave.bottom};
}
bool inside(const D2D1_RECT_F& r, float x, float y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }

std::wstring timePoint(double s) {
    wchar_t t[32];
    swprintf(t, 32, L"%d:%02d", (int)s / 60, (int)s % 60);
    return t;
}

// A file to drop into other programs
class FilePackage : public IDataObject {
public:
    explicit FilePackage(std::wstring p) : path_(std::move(p)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID i, void** o) override {
        if (i == IID_IUnknown || i == IID_IDataObject) { *o = this; AddRef(); return S_OK; }
        *o = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&n_); }
    ULONG STDMETHODCALLTYPE Release() override { const LONG n = InterlockedDecrement(&n_); if (!n) delete this; return n; }
    HRESULT STDMETHODCALLTYPE GetData(FORMATETC* f, STGMEDIUM* m) override {
        const HRESULT r = QueryGetData(f);
        if (r != S_OK) return r;
        const size_t symbol = path_.size() + 2;
        HGLOBAL g = GlobalAlloc(GHND, sizeof(DROPFILES) + symbol * sizeof(wchar_t));
        if (!g) return E_OUTOFMEMORY;
        auto* d = static_cast<DROPFILES*>(GlobalLock(g));
        d->pFiles = sizeof(DROPFILES);
        d->fWide = TRUE;
        std::copy(path_.begin(), path_.end(), reinterpret_cast<wchar_t*>(d + 1));
        GlobalUnlock(g);
        m->tymed = TYMED_HGLOBAL; m->hGlobal = g; m->pUnkForRelease = nullptr;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC*, STGMEDIUM*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC* f) override {
        if (!f) return E_INVALIDARG;
        if (f->cfFormat != CF_HDROP) return DV_E_FORMATETC;
        if (!(f->tymed & TYMED_HGLOBAL)) return DV_E_TYMED;
        return f->dwAspect == DVASPECT_CONTENT ? S_OK : DV_E_DVASPECT;
    }
    HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC*, FORMATETC* o) override { if (o) o->ptd = nullptr; return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetData(FORMATETC*, STGMEDIUM*, BOOL) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD r, IEnumFORMATETC** e) override {
        if (r != DATADIR_GET) return E_NOTIMPL;
        FORMATETC f{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
        return SHCreateStdEnumFmtEtc(1, &f, e);
    }
    HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override { return OLE_E_ADVISENOTSUPPORTED; }
    HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }
    HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA**) override { return OLE_E_ADVISENOTSUPPORTED; }
private:
    virtual ~FilePackage() = default;
    LONG n_ = 1;
    std::wstring path_;
};

class DragSource : public IDropSource {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID i, void** o) override {
        if (i == IID_IUnknown || i == IID_IDropSource) { *o = this; AddRef(); return S_OK; }
        *o = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&n_); }
    ULONG STDMETHODCALLTYPE Release() override { const LONG n = InterlockedDecrement(&n_); if (!n) delete this; return n; }
    HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL esc, DWORD t) override {
        return esc ? DRAGDROP_S_CANCEL : (t & MK_LBUTTON) ? S_OK : DRAGDROP_S_DROP;
    }
    HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) override { return DRAGDROP_S_USEDEFAULTCURSORS; }
private:
    virtual ~DragSource() = default;
    LONG n_ = 1;
};

// Folder for dragged files; our own files older than one day are removed
std::wstring dragFile() {
    wchar_t t[MAX_PATH];
    GetTempPathW(MAX_PATH, t);
    const std::wstring o = std::wstring(t) + L"VoiceMidi";
    CreateDirectoryW(o.c_str(), nullptr);
    WIN32_FIND_DATAW f;
    FILETIME nowTime;
    GetSystemTimeAsFileTime(&nowTime);
    auto number = [](FILETIME x) { return ((ULONGLONG)x.dwHighDateTime << 32) | x.dwLowDateTime; };
    HANDLE h = FindFirstFileW((o + L"\\Mel*.mid").c_str(), &f);
    if (h != INVALID_HANDLE_VALUE) {
        do if (number(nowTime) - number(f.ftLastWriteTime) > 864000000000ULL) DeleteFileW((o + L"\\" + f.cFileName).c_str());
        while (FindNextFileW(h, &f));
        FindClose(h);
    }
    SYSTEMTIME s;
    GetLocalTime(&s);
    // Two windows can drag in the same second: never overwrite an existing file
    for (int i = 1;; ++i) {
        wchar_t n[80];
        if (i == 1) swprintf(n, 80, L"\\Melody %02d-%02d-%02d.mid", s.wHour, s.wMinute, s.wSecond);
        else swprintf(n, 80, L"\\Melody %02d-%02d-%02d (%d).mid", s.wHour, s.wMinute, s.wSecond, i);
        HANDLE d = CreateFileW((o + n).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (d != INVALID_HANDLE_VALUE) CloseHandle(d);
        if (d != INVALID_HANDLE_VALUE || i > 50) return o + n;
    }
}
}  // namespace

PluginWindow::PluginWindow(MelodyPlugin* p) : CPluginView(nullptr), plugin_(p) {
    plugin_->addRef();
    rect = ViewRect(0, 0, (int32)B, (int32)H);
}

PluginWindow::~PluginWindow() {
    if (window_) removed();
    plugin_->release();
}

tresult PLUGIN_API PluginWindow::isPlatformTypeSupported(FIDString t) {
    return t && FIDStringsEqual(t, kPlatformTypeHWND) ? kResultTrue : kResultFalse;
}

tresult PLUGIN_API PluginWindow::attached(void* parentWindow, FIDString t) {
    if (isPlatformTypeSupported(t) != kResultTrue || window_) return kResultFalse;
    const HINSTANCE inst = (HINSTANCE)moduleHandle;
    WNDCLASSEXW k{};
    k.cbSize = sizeof k;
    k.style = CS_DBLCLKS;
    k.lpfnWndProc = windowProc;
    k.hInstance = inst;
    k.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    k.lpszClassName = kClassName;
    RegisterClassExW(&k);   // already registered is fine

    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr, (void**)&d2d_)) ||
        FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&fonts_)))
        return kResultFalse;
    auto format = [&](IDWriteTextFormat*& f, float g, DWRITE_FONT_WEIGHT w, DWRITE_TEXT_ALIGNMENT a) {
        fonts_->CreateTextFormat(L"Bahnschrift", nullptr, w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, g, L"en-us", &f);
        if (!f) return;
        f->SetTextAlignment(a);
        f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    };
    format(fTitle_, 21, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    format(fText_, 16, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
    format(fRight_, 14, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING);
    format(fButton_, 16, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
    format(fTiny_, 12, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER);
    format(fCenter_, 16, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER);
    format(fBig_, 34, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
    format(fLine_, 13, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
    format(fChoice_, 15, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
    format(fParagraph_, 14, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
    if (fParagraph_) {
        fParagraph_->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
        fParagraph_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        fParagraph_->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, 19, 15);
    }
    format(fNote_, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);

    ole_ = SUCCEEDED(OleInitialize(nullptr));
    window_ = CreateWindowExW(0, kClassName, L"VoiceMidi", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, 0, 0,
                               rect.getWidth(), rect.getHeight(), (HWND)parentWindow, nullptr, inst, this);
    if (!window_) return kResultFalse;
    lastSound_ = lastBlock_ = GetTickCount64();
    SetTimer(window_, kClock, 33, nullptr);
    return CPluginView::attached(parentWindow, t);
}

tresult PLUGIN_API PluginWindow::removed() {
    if (window_) {
        KillTimer(window_, kClock);
        SetWindowLongPtrW(window_, GWLP_USERDATA, 0);
        DestroyWindow(window_);
        window_ = nullptr;
    }
    available(surface_);
    for (auto* f : {&fTitle_, &fText_, &fRight_, &fButton_, &fTiny_, &fCenter_, &fBig_, &fNote_, &fLine_, &fChoice_, &fParagraph_}) available(*f);
    available(fonts_);
    available(d2d_);
    if (ole_) OleUninitialize(), ole_ = false;
    return CPluginView::removed();
}

tresult PLUGIN_API PluginWindow::onSize(ViewRect* r) {
    if (!r) return kInvalidArgument;
    rect = *r;
    if (window_) MoveWindow(window_, 0, 0, r->getWidth(), r->getHeight(), TRUE);
    return kResultTrue;
}

tresult PLUGIN_API PluginWindow::checkSizeConstraint(ViewRect* r) {
    if (!r) return kInvalidArgument;
    const float f = std::clamp(std::min(r->getWidth() / B, r->getHeight() / H), 0.7f, 3.f);
    r->right = r->left + (int32)std::lround(B * f);
    r->bottom = r->top + (int32)std::lround(H * f);
    return kResultTrue;
}

tresult PLUGIN_API PluginWindow::setContentScaleFactor(ScaleFactor f) {
    if (!(f >= 0.5f && f <= 4.f)) return kResultFalse;
    ViewRect r(0, 0, (int32)std::lround(B * f), (int32)std::lround(H * f));
    if (plugFrame) plugFrame->resizeView(this, &r);
    else rect = r;
    return kResultTrue;
}

LRESULT CALLBACK PluginWindow::windowProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCCREATE) {
        auto* o = static_cast<PluginWindow*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)o);
        o->window_ = h;
    }
    auto* o = reinterpret_cast<PluginWindow*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    return o ? o->messageText(m, w, l) : DefWindowProcW(h, m, w, l);
}

LRESULT PluginWindow::messageText(UINT m, WPARAM w, LPARAM l) {
    const HWND h = window_;
    RECT c;
    GetClientRect(h, &c);
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_TIMER: if (w == kClock) clocks(); return 0;
    case WM_SIZE:
        if (surface_) surface_->Resize({(UINT32)std::max<LONG>(1, c.right), (UINT32)std::max<LONG>(1, c.bottom)});
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        if (!surface_)
            d2d_->CreateHwndRenderTarget(
                D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(), 96, 96),
                D2D1::HwndRenderTargetProperties(h, {(UINT32)std::max<LONG>(1, c.right), (UINT32)std::max<LONG>(1, c.bottom)}), &surface_);
        if (surface_) {
            surface_->BeginDraw();
            drawAll(surface_, (float)c.right, (float)c.bottom);
            if (surface_->EndDraw() == D2DERR_RECREATE_TARGET) { available(surface_); InvalidateRect(h, nullptr, FALSE); }
        }
        EndPaint(h, &ps);
        return 0;
    }
    case WM_PRINTCLIENT: {
        ID2D1DCRenderTarget* z = nullptr;
        const auto e = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),  96, 96);
        d2d_->CreateDCRenderTarget(&e, &z);
        if (z) {
            if (SUCCEEDED(z->BindDC((HDC)w, &c))) {
                z->BeginDraw();
                drawAll(z, (float)c.right, (float)c.bottom);
                z->EndDraw();
            }
            z->Release();
        }
        return 0;
    }
    case WM_MOUSEMOVE: {
        const int k = hits(l);
        if (k != hover_) {
            hover_ = k;
            TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0};
            TrackMouseEvent(&t);
            InvalidateRect(h, nullptr, FALSE);
        }
        if (pressed_ == DragNotes && (w & MK_LBUTTON) &&
            (std::abs(GET_X_LPARAM(l) - pressPoint_.x) > 4 || std::abs(GET_Y_LPARAM(l) - pressPoint_.y) > 4)) {
            pressed_ = Nothing;
            ReleaseCapture();
            startDrag();
        }
        return 0;
    }
    case WM_MOUSELEAVE: hover_ = Nothing; InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT && hover_ != Nothing && isActive(hover_)) { SetCursor(LoadCursorW(nullptr, IDC_HAND)); return TRUE; }
        break;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        pressed_ = hits(l);
        // A click next to an open panel closes it; the button below still reacts
        if (panel_ != Panel::Closed && pressed_ != PanelBackground && pressed_ != HearSong && pressed_ != KeyField && pressed_ != FindKey &&
            !(pressed_ >= KeyFirst && pressed_ < NoteFirst)) panel_ = Panel::Closed;
        if (pressed_ != Nothing && !isActive(pressed_)) {
            if (pressed_ < Count && plugin_->status() != Status::Recording && plugin_->status() != Status::Detecting) showMessage(L"Record a melody first.");
            pressed_ = Nothing;
        }
        pressPoint_ = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        if (pressed_ != Nothing) SetCapture(h);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_LBUTTONUP: {
        const int k = pressed_;
        pressed_ = Nothing;
        if (GetCapture() == h) ReleaseCapture();
        InvalidateRect(h, nullptr, FALSE);
        if (k != Nothing && hits(l) == k) press(k);
        return 0;
    }
    case WM_CAPTURECHANGED: pressed_ = Nothing; InvalidateRect(h, nullptr, FALSE); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

bool PluginWindow::isActive(int k) const {
    const Status z = plugin_->status();
    const bool available = z != Status::Detecting && z != Status::Recording;
    if (k == Record) return available || (z == Status::Recording && !plugin_->live());
    if (k == Live) return available || plugin_->live();
    if (k == HearSong) return available && plugin_->listening() != MelodyPlugin::SongListening::Calculating;
    if (k == TestNotes) return !plugin_->testRunning();
    if (k == PanelBackground) return false;
    if (k >= KeyField) return true;
    return z == Status::Ready;
}

// From bottom to top; the last hit wins
std::vector<PluginWindow::Surface> PluginWindow::areas() const {
    std::vector<Surface> f;
    for (int i = 0; i < Count; ++i) f.push_back({kButtons[i], i});
    f.push_back({kKeyField, KeyField});
    f.push_back({kFindKey, FindKey});
    const Status z = plugin_->status();
    const bool live = plugin_->live();
    if (plugin_->key() == kKeyCustom && (live || (z != Status::Recording && z != Status::Detecting && z != Status::Error))) {
        int low, high;
        toneRange(low, high);
        const float rh = (BH - HEADER - (live ? LIVE_FOOTER : 0)) / (high - low + 1);
        for (int t = low; t <= high; ++t) f.push_back({box(BX - 40, BY + HEADER + (high - t) * rh, BB + 40, rh), NoteFirst + t});
        for (bool s : {false, true}) for (int t = 0; t < 12; ++t) if (black(t) == s) f.push_back({pianoKeyBox(t), NoteFirst + 60 + t});
    }
    if (live) f.push_back({kTestButton, TestNotes});
    if (panel_ == Panel::Keys) {
        f.push_back({kKeyPanel, PanelBackground});
        for (int k = 0; k <= kKeyCustom; ++k) f.push_back({keyBox(k), KeyFirst + k});
    } else if (panel_ == Panel::Finder) {
        f.push_back({kFinderPanel, PanelBackground});
        f.push_back({kSongButton, HearSong});
        const KeySuggestion v[] = {plugin_->melodySuggestion(), MelodyPlugin::songSuggestion()};
        for (int q = 0; q < 2; ++q)
            if (v[q].keys[0]) for (int i = 0; i < 3; ++i) f.push_back({suggestionBox(q, i), KeyFirst + v[q].keys[i]});
    }
    return f;
}

int PluginWindow::hits(LPARAM l) const {
    RECT c;
    GetClientRect(window_, &c);
    const float f = std::max(0.01f, std::min(c.right / B, c.bottom / H));
    const float x = (GET_X_LPARAM(l) - (c.right - B * f) / 2) / f, y = (GET_Y_LPARAM(l) - (c.bottom - H * f) / 2) / f;
    int id = Nothing;
    for (auto& a : areas()) if (inside(a.r, x, y)) id = a.id;
    return id;
}

void PluginWindow::press(int k) {
    messageUntil_ = 0;
    if (k <= Live) lastSound_ = lastBlock_ = GetTickCount64();
    if (k == Record) plugin_->status() == Status::Recording ? plugin_->stopRecording() : plugin_->startRecording();
    else if (k == Live) {
        if (plugin_->live()) plugin_->stopRecording();
        else liveLow_ = 58, liveHigh_ = 75, plugin_->startLive();
    }
    else if (k == Listen) plugin_->toggleListening();
    else if (k == DragNotes) showMessage(L"Hold the mouse button and drag into the piano roll.");
    else if (k == Save) save();
    else if (k == KeyField) panel_ = panel_ == Panel::Keys ? Panel::Closed : Panel::Keys;
    else if (k == FindKey) panel_ = panel_ == Panel::Finder ? Panel::Closed : Panel::Finder;
    else if (k == TestNotes) plugin_->testNotes();
    else if (k == HearSong) {
        if (plugin_->listening() == MelodyPlugin::SongListening::Hearing) {
            if (plugin_->heardSeconds() < 5) showMessage(L"Too short. Play the song for at least 5 seconds.", true);
            plugin_->songDone();
        } else plugin_->hearSong();
    }
    else if (k >= NoteFirst) plugin_->toggleCustom(k - NoteFirst);
    else if (k >= KeyFirst) {
        plugin_->setKey(k - KeyFirst);
        panel_ = Panel::Closed;
    }
    InvalidateRect(window_, nullptr, FALSE);
}

void PluginWindow::showMessage(const wchar_t* t, bool warning) {
    message_ = t;
    messageWarns_ = warning;
    messageUntil_ = GetTickCount64() + 5000;
    if (window_) InvalidateRect(window_, nullptr, FALSE);
}

void PluginWindow::startDrag() {
    const std::wstring p = dragFile();
    if (!writeMidi(p, *plugin_->melody(), plugin_->timing())) { showMessage(L"The MIDI file could not be created.", true); return; }
    addRef();   // the music program could close the window during the drag
    auto* d = new FilePackage(p);
    auto* q = new DragSource;
    DWORD effect = 0;
    const HRESULT r = DoDragDrop(d, q, DROPEFFECT_COPY, &effect);
    d->Release();
    q->Release();
    if (window_) {
        if (r == DRAGDROP_S_DROP && effect != DROPEFFECT_NONE) showMessage(L"Notes dropped.");
        else if (r == DRAGDROP_S_DROP) showMessage(L"That doesn't work here. Drag into the piano roll.", true);
    }
    release();
}

void PluginWindow::save() {
    addRef();
    const auto m = plugin_->melody();
    const Timing t = plugin_->timing();
    IFileSaveDialog* d = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) {
        const COMDLG_FILTERSPEC mode{L"MIDI file", L"*.mid"};
        d->SetFileTypes(1, &mode);
        d->SetDefaultExtension(L"mid");
        d->SetFileName(L"Melody.mid");
        d->SetTitle(L"Save melody as MIDI");
        if (SUCCEEDED(d->Show(GetAncestor(window_, GA_ROOT)))) {
            IShellItem* s = nullptr;
            PWSTR p = nullptr;
            if (SUCCEEDED(d->GetResult(&s)) && SUCCEEDED(s->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
                const bool ok = writeMidi(p, *m, t);
                showMessage(ok ? L"MIDI file saved." : L"Saving failed. Choose another folder.", !ok);
                CoTaskMemFree(p);
            }
            if (s) s->Release();
        }
        d->Release();
    } else showMessage(L"The save window could not be opened.", true);
    release();
}

void PluginWindow::clocks() {
    plugin_->maintain();
    const ULONGLONG nowTime = GetTickCount64();
    const float p = plugin_->takeLevel();
    if (p > 0.002f) lastSound_ = nowTime;
    if (plugin_->blocks() != blocks_) blocks_ = plugin_->blocks(), lastBlock_ = nowTime;
    // Split as in the design: half green, then yellow, orange, red
    const float db = 20 * std::log10(p + 1e-6f);
    static constexpr float kDb[] = {-60, -18, -6, -3, 0, 3}, kPath[] = {0, .505f, .76f, .84f, .93f, 1};
    float way = db >= 3 ? 1.f : 0.f;
    for (int i = 0; i < 5; ++i) if (db >= kDb[i] && db < kDb[i + 1]) way = kPath[i] + (kPath[i + 1] - kPath[i]) * (db - kDb[i]) / (kDb[i + 1] - kDb[i]);
    level_ = std::max(way, level_ - 0.025f);
    if (level_ >= hold_) hold_ = level_, holdUntil_ = nowTime + 1200;
    else if (nowTime > holdUntil_) hold_ = std::max(level_, hold_ - 0.012f);
    const bool isAlive = plugin_->status() == Status::Recording || plugin_->status() == Status::Detecting || plugin_->isPlaying() ||
                      plugin_->listening() != MelodyPlugin::SongListening::Idle || std::abs(hold_ - level_) > 0.004f;
    const bool messageGone = messageUntil_ && nowTime > messageUntil_;
    if (messageGone) messageUntil_ = 0;
    if (isAlive || messageGone || snapshot_ != plugin_->snapshot() || std::abs(level_ - shown_) > 0.004f) {
        snapshot_ = plugin_->snapshot();
        shown_ = level_;
        InvalidateRect(window_, nullptr, FALSE);
    }
}

std::wstring PluginWindow::statusLine(bool& warning) const {
    warning = false;
    const ULONGLONG nowTime = GetTickCount64();
    const Status z = plugin_->status();
    if (z == Status::Recording) {
        warning = true;
        if (nowTime - lastBlock_ > 1500) return L"No audio is coming in. Check your audio settings.";
        if (nowTime - lastSound_ > 2000 && plugin_->liveTone() < 0) return L"No sound. Choose your microphone as this track's input.";
        if (plugin_->live() && !plugin_->noteOutput()) return L"Your music program doesn't accept live notes here.";
        warning = false;
        if (plugin_->live()) return L"Live is on. Your microphone is muted meanwhile.";
        return L"Recording, up to 2 minutes";
    }
    if (messageUntil_) { warning = messageWarns_; return message_; }
    if (plugin_->isPlaying()) return L"Playing the detected notes";
    if (plugin_->listening() == MelodyPlugin::SongListening::Hearing) return L"Listening to your song";
    if (plugin_->key() == kKeyCustom && !plugin_->custom()) return L"Click the notes you want to allow.";
    if (z == Status::Detecting) return L"Detecting notes";
    if (z == Status::Ready) {
        const auto n = plugin_->melody()->notes.size();
        wchar_t t[96];
        swprintf(t, 96, L"%d %ls, tempo %.4g", (int)n, n == 1 ? L"note" : L"notes", plugin_->timing().tempo);
        return t;
    }
    if (z == Status::Error) { warning = true; return L"Detection failed"; }
    if (z == Status::NoNotes) { warning = true; return L"No melody found"; }
    return L"Ready";
}

void PluginWindow::text(ID2D1RenderTarget* z, const std::wstring& s, IDWriteTextFormat* f, D2D1_RECT_F r, D2D1_COLOR_F c) {
    if (f) z->DrawText(s.c_str(), (UINT32)s.size(), f, r, PaintBrush(z, c), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}

void PluginWindow::drawAll(ID2D1RenderTarget* z, float wide, float pitchHeight) {
    z->Clear(colorOf(0x0A0A0C));
    const float f = std::min(wide / B, pitchHeight / H);
    z->SetTransform(D2D1::Matrix3x2F::Scale(f, f) * D2D1::Matrix3x2F::Translation((wide - B * f) / 2, (pitchHeight - H * f) / 2));
    z->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

    housing(z);
    headerLine(z);
    stage(z);
    // Glass over the display: a faint strip of light at the top
    gradient(z, {kGlass.left + 1, kGlass.top + 1, kGlass.right - 1, kGlass.top + 46}, 9, colorOf(0xFFFFFF, 0.045f), colorOf(0xFFFFFF, 0));
    levelMeter(z);
    keyField(z);
    desk(z);
    noteField(z);

    if (panel_ == Panel::Keys) keyPanel(z);
    else if (panel_ == Panel::Finder) finderPanel(z);
    z->SetTransform(D2D1::Matrix3x2F::Identity());
}

// Body: dark metal, two red plates, black glass
void PluginWindow::housing(ID2D1RenderTarget* z) {
    gradient(z, box(0, 0, B, H), 0, colorOf(0x2B2B2F), colorOf(0x141416));
    grain(z, box(0, 0, B, H));
    z->DrawLine({0, 0.5f}, {B, 0.5f}, PaintBrush(z, colorOf(0xFFFFFF, 0.16f)), 1);

    const auto plate = [&](const D2D1_RECT_F& r, uint32_t upper, uint32_t lower) {
        z->FillRoundedRectangle({{r.left - 2, r.top - 2, r.right + 2, r.bottom + 2}, 11, 11}, PaintBrush(z, colorOf(0x000000, 0.55f)));
        gradient(z, r, 9, colorOf(upper), colorOf(lower));
        grain(z, r);
        z->DrawLine({r.left + 9, r.top + 0.5f}, {r.right - 9, r.top + 0.5f}, PaintBrush(z, colorOf(0xFFFFFF, 0.2f)), 1);
        z->DrawLine({r.left + 9, r.bottom - 0.5f}, {r.right - 9, r.bottom - 0.5f}, PaintBrush(z, colorOf(0x000000, 0.5f)), 1);
        for (float x : {r.left + 12, r.right - 12}) screw(z, x, r.top + 12);
        for (float x : {r.left + 12, r.right - 12}) screw(z, x, r.bottom - 12);
    };
    plate(kKeyPlate, 0x8A221E, 0x561210);
    plate(kCenterPlate, 0x1D1D20, 0x0E0E10);
    plate(kNotesPlate, 0x8A221E, 0x561210);

    const bool openLevel = plugin_->status() == Status::Recording;
    for (const D2D1_RECT_F& r : {kGlass, kMeterGlass}) {
        z->FillRoundedRectangle({{r.left - 3, r.top - 3, r.right + 3, r.bottom + 3}, 13, 13}, PaintBrush(z, colorOf(0x000000, 0.6f)));
        z->DrawRoundedRectangle({{r.left - 2.5f, r.top - 2.5f, r.right + 2.5f, r.bottom + 2.5f}, 12, 12}, PaintBrush(z, colorOf(0xFFFFFF, 0.08f)), 1);
        z->FillRoundedRectangle({r, 10, 10}, PaintBrush(z, cGlass));
    }
    // The edge of the display glows while recording
    if (openLevel) {
        for (float b : {10.f, 6.f, 3.f}) z->DrawRoundedRectangle({kGlass, 10, 10}, PaintBrush(z, colorOf(0xFF2A24, 0.10f)), b);
        z->DrawRoundedRectangle({kGlass, 10, 10}, PaintBrush(z, cRed), 1.5f);
    }
}

void PluginWindow::screw(ID2D1RenderTarget* z, float x, float y) {
    z->FillEllipse({{x, y + 0.7f}, 4.6f, 4.6f}, PaintBrush(z, colorOf(0x000000, 0.5f)));
    ball(z, x, y, 4, colorOf(0x8C8C92), colorOf(0x3A3A3F));
    z->DrawLine({x - 2.3f, y - 1.6f}, {x + 2.3f, y + 1.6f}, PaintBrush(z, colorOf(0x17171A)), 1.2f);
}

void PluginWindow::gradient(ID2D1RenderTarget* z, D2D1_RECT_F r, float roundButton, D2D1_COLOR_F upper, D2D1_COLOR_F lower) {
    const D2D1_GRADIENT_STOP s[] = {{0, upper}, {1, lower}};
    ID2D1GradientStopCollection* g = nullptr;
    ID2D1LinearGradientBrush* p = nullptr;
    if (SUCCEEDED(z->CreateGradientStopCollection(s, 2, &g)) &&
        SUCCEEDED(z->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({r.left, r.top}, {r.left, r.bottom}), g, &p))) {
        if (roundButton > 0) z->FillRoundedRectangle({r, roundButton, roundButton}, p);
        else z->FillRectangle(r, p);
    }
    available(p); available(g);
}

// Curved surface: light from the top left
void PluginWindow::ball(ID2D1RenderTarget* z, float x, float y, float r, D2D1_COLOR_F bright, D2D1_COLOR_F dark) {
    const D2D1_GRADIENT_STOP s[] = {{0, bright}, {1, dark}};
    ID2D1GradientStopCollection* g = nullptr;
    ID2D1RadialGradientBrush* p = nullptr;
    if (SUCCEEDED(z->CreateGradientStopCollection(s, 2, &g)) &&
        SUCCEEDED(z->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties({x, y}, {-r * 0.35f, -r * 0.5f}, r * 1.25f, r * 1.25f), g, &p)))
        z->FillEllipse({{x, y}, r, r}, p);
    available(p); available(g);
}

void PluginWindow::glow(ID2D1RenderTarget* z, float x, float y, float r, D2D1_COLOR_F c) {
    D2D1_COLOR_F way = c;
    way.a = 0;
    const D2D1_GRADIENT_STOP s[] = {{0, c}, {1, way}};
    ID2D1GradientStopCollection* g = nullptr;
    ID2D1RadialGradientBrush* p = nullptr;
    if (SUCCEEDED(z->CreateGradientStopCollection(s, 2, &g)) &&
        SUCCEEDED(z->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties({x, y}, {0, 0}, r, r), g, &p)))
        z->FillEllipse({{x, y}, r, r}, p);
    available(p); available(g);
}

// Fine grain like painted sheet metal
void PluginWindow::grain(ID2D1RenderTarget* z, D2D1_RECT_F r) {
    static const std::vector<uint32_t> speck = [] {
        std::vector<uint32_t> k(128 * 128);
        uint32_t s = 1;
        for (auto& p : k) {
            s = s * 1664525u + 1013904223u;
            const uint32_t a = (s >> 24) % 13;
            p = (s >> 20) & 1 ? (a << 24 | a << 16 | a << 8 | a) : a << 25;
        }
        return k;
    }();
    ID2D1Bitmap* b = nullptr;
    ID2D1BitmapBrush* p = nullptr;
    if (SUCCEEDED(z->CreateBitmap({128, 128}, speck.data(), 128 * 4, D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), &b)) &&
        SUCCEEDED(z->CreateBitmapBrush(b, D2D1::BitmapBrushProperties(D2D1_EXTEND_MODE_WRAP, D2D1_EXTEND_MODE_WRAP), &p)))
        z->FillRoundedRectangle({r, 9, 9}, p);
    available(p); available(b);
}

// Arc of a dial; angles in degrees, 0 = right, clockwise
void PluginWindow::arc(ID2D1RenderTarget* z, float x, float y, float r, float fromWhere, float until, float thickness, D2D1_COLOR_F c) {
    if (until - fromWhere < 0.5f) return;
    const auto position = [&](float w) { return D2D1_POINT_2F{x + r * std::cos(w * 0.0174533f), y + r * std::sin(w * 0.0174533f)}; };
    polyline(z, thickness, c, [&](ID2D1GeometrySink* q) {
        q->BeginFigure(position(fromWhere), D2D1_FIGURE_BEGIN_HOLLOW);
        q->AddArc({position(until), {r, r}, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, until - fromWhere > 180 ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL});
        q->EndFigure(D2D1_FIGURE_END_OPEN);
    });
}

void PluginWindow::polyline(ID2D1RenderTarget* z, float thickness, D2D1_COLOR_F c, const std::function<void(ID2D1GeometrySink*)>& drawPath) {
    ID2D1PathGeometry* g = nullptr;
    ID2D1GeometrySink* q = nullptr;
    ID2D1StrokeStyle* s = nullptr;
    ID2D1Factory* fa = nullptr;
    z->GetFactory(&fa);
    if (SUCCEEDED(fa->CreatePathGeometry(&g)) && SUCCEEDED(g->Open(&q))) {
        drawPath(q);
        q->Close();
        fa->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND), nullptr, 0, &s);
        if (thickness > 0) z->DrawGeometry(g, PaintBrush(z, c), thickness, s);
        else z->FillGeometry(g, PaintBrush(z, c));
    }
    available(s); available(q); available(g); available(fa);
}

// Wordmark as a neon tube, our own letters made of one line
void PluginWindow::wordmark(ID2D1RenderTarget* z, float x0, float y0, float g) {
    const auto drawPath = [&](ID2D1GeometrySink* q) {
        float x = x0;
        const auto p = [&](float a, float b) { return D2D1_POINT_2F{x + a * g, y0 + b * g}; };
        const auto pull = [&](std::initializer_list<D2D1_POINT_2F> v, bool closed = false) {
            auto i = v.begin();
            q->BeginFigure(*i, D2D1_FIGURE_BEGIN_HOLLOW);
            while (++i != v.end()) q->AddLine(*i);
            q->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
        };
        for (const char* c = "VOICEMIDI"; *c; ++c) {
            float b = 0;
            switch (*c) {
            case 'V': pull({p(0, 0), p(8, 22), p(16, 0)}); b = 16; break;
            case 'O': pull({p(5, 0), p(11, 0), p(16, 5), p(16, 17), p(11, 22), p(5, 22), p(0, 17), p(0, 5)}, true); b = 16; break;
            case 'I': pull({p(0, 0), p(0, 22)}); break;
            case 'C': pull({p(14, 0), p(5, 0), p(0, 5), p(0, 17), p(5, 22), p(14, 22)}); b = 14; break;
            case 'E': pull({p(13, 0), p(0, 0), p(0, 22), p(13, 22)}); pull({p(0, 11), p(10, 11)}); b = 13; break;
            case 'M': pull({p(0, 22), p(0, 0), p(9, 12), p(18, 0), p(18, 22)}); b = 18; break;
            case 'D': pull({p(0, 0), p(10, 0), p(15, 5), p(15, 17), p(10, 22), p(0, 22)}, true); b = 15; break;
            }
            x += (b + 9) * g;
        }
    };
    polyline(z, 15, colorOf(0xFF2A24, 0.05f), drawPath);
    polyline(z, 10, colorOf(0xFF2A24, 0.09f), drawPath);
    polyline(z, 6, colorOf(0xFF2A24, 0.20f), drawPath);
    polyline(z, 2.8f, cRed, drawPath);
    polyline(z, 1, colorOf(0xFFD0C8), drawPath);
}

void PluginWindow::switchButton(ID2D1RenderTarget* z, D2D1_RECT_F r, const std::wstring& s, int id, bool chosen, const wchar_t* lower) {
    const bool overIt = hover_ == id && isActive(id), low = pressed_ == id;
    if (chosen) {
        z->FillRoundedRectangle({{r.left - 3, r.top - 3, r.right + 3, r.bottom + 3}, 10, 10}, PaintBrush(z, colorOf(0xFF2A24, 0.18f)));
        gradient(z, r, 7, colorOf(0xFF5148), colorOf(0xEA1A17));
    } else {
        gradient(z, r, 7, colorOf(overIt ? 0x3E3E45 : 0x2C2C31), colorOf(low ? 0x101012 : overIt ? 0x2A2A2F : 0x1A1A1D));
        z->DrawRoundedRectangle({{r.left + .5f, r.top + .5f, r.right - .5f, r.bottom - .5f}, 7, 7}, PaintBrush(z, overIt ? colorOf(0xFF2A24, 0.7f) : colorOf(0xFFFFFF, 0.10f)), 1);
    }
    const D2D1_COLOR_F c = chosen ? cInk : isActive(id) ? cText : cOff;
    if (lower) {
        text(z, s, fChoice_, {r.left, r.top + 4, r.right, r.top + 26}, c);
        text(z, lower, fTiny_, {r.left, r.top + 25, r.right, r.bottom - 3}, chosen ? cInk : cQuiet);
    } else text(z, s, fChoice_, r, c);
}

void PluginWindow::headerLine(ID2D1RenderTarget* z) {
    wordmark(z, 40, 19, 1);
    text(z, L"Outsideuni", fLine_, box(230, 19, 90, 24), cQuiet);

    // Status field with lamp
    const D2D1_RECT_F r{440, 13, 976, 47};
    z->FillRoundedRectangle({r, 17, 17}, PaintBrush(z, cGlass));
    z->DrawRoundedRectangle({{r.left + .5f, r.top + .5f, r.right - .5f, r.bottom - .5f}, 17, 17}, PaintBrush(z, colorOf(0xFFFFFF, 0.10f)), 1);
    bool warns = false;
    const std::wstring s = statusLine(warns);
    const Status st = plugin_->status();
    const D2D1_COLOR_F lamp = warns ? cWarn : st == Status::Recording || st == Status::Detecting || plugin_->isPlaying() ||
        plugin_->listening() != MelodyPlugin::SongListening::Idle ? cRed : st == Status::Ready ? colorOf(0x4BD37B) : colorOf(0x77777F);
    D2D1_COLOR_F halo = lamp;
    halo.a = 0.45f;
    glow(z, 460, 30, 13, halo);
    z->FillEllipse({{460, 30}, 4, 4}, PaintBrush(z, lamp));
    text(z, s, fText_, {478, r.top, r.right - 14, r.bottom}, warns ? cWarn : cText);
}

// Left plate: set and find the key
void PluginWindow::keyField(ID2D1RenderTarget* z) {
    text(z, L"Key", fChoice_, {kKeyField.left, 480, kKeyField.right, 506}, cText);
    const bool openNote = panel_ == Panel::Keys, on = plugin_->key() != kKeyOff, overIt = hover_ == KeyField;
    z->FillRoundedRectangle({kKeyField, 7, 7}, PaintBrush(z, cGlass));
    z->DrawRoundedRectangle({{kKeyField.left + .5f, kKeyField.top + .5f, kKeyField.right - .5f, kKeyField.bottom - .5f}, 7, 7},
                            PaintBrush(z, openNote || overIt ? cRed : colorOf(0x000000, 0.6f)), 1.5f);
    text(z, widen(keyName(plugin_->key())), fTitle_, {kKeyField.left + 14, kKeyField.top, kKeyField.right - 34, kKeyField.bottom}, on ? cLightRed : cText);
    const float px = kKeyField.right - 21, py = (kKeyField.top + kKeyField.bottom) / 2, d = openNote ? -2.8f : 2.8f;
    polyline(z, 2, overIt || openNote ? cText : cQuiet, [&](ID2D1GeometrySink* q) {
        q->BeginFigure({px - 6, py - d}, D2D1_FIGURE_BEGIN_HOLLOW);
        q->AddLine({px, py + d});
        q->AddLine({px + 6, py - d});
        q->EndFigure(D2D1_FIGURE_END_OPEN);
    });

    // One octave: allowed notes glow, clickable with "Custom"
    const bool custom = plugin_->key() == kKeyCustom;
    const uint16_t mask = custom ? plugin_->custom() : plugin_->mask();
    z->FillRoundedRectangle({{kOctave.left - 3, kOctave.top - 3, kOctave.right + 3, kOctave.bottom + 3}, 6, 6}, PaintBrush(z, colorOf(0x000000, 0.65f)));
    for (int passNumber = 0; passNumber < 2; ++passNumber)
        for (int t = 0; t < 12; ++t) {
            if (black(t) != (passNumber == 1)) continue;
            const D2D1_RECT_F r = pianoKeyBox(t);
            const bool placed = on && allowed(mask, t), mouse = custom && hover_ >= NoteFirst && (hover_ - NoteFirst) % 12 == t;
            if (black(t)) {
                z->FillRoundedRectangle({{r.left - 1.5f, r.top, r.right + 1.5f, r.bottom + 1.5f}, 3, 3}, PaintBrush(z, colorOf(0x000000)));
                gradient(z, r, 2.5f, colorOf(mouse ? 0x57575F : 0x38383D), colorOf(0x151517));
            } else gradient(z, r, 3, colorOf(on && !placed ? 0x77747A : mouse ? 0xFFFFFF : 0xEDE8E6), colorOf(on && !placed ? 0x5B585E : 0xC9C3C2));
            if (placed) {
                const float mx = (r.left + r.right) / 2, my = r.bottom - (black(t) ? 9.f : 11.f);
                glow(z, mx, my, 10, colorOf(0xFF2A24, 0.55f));
                z->FillEllipse({{mx, my}, 3.6f, 3.6f}, PaintBrush(z, cRed));
            }
        }
    switchButton(z, kFindKey, L"Find key", FindKey, panel_ == Panel::Finder);
}

// Center: big record button with a glowing arc, Live on the left, Listen on the right
void PluginWindow::desk(ID2D1RenderTarget* z) {
    const Status st = plugin_->status();
    const bool live = plugin_->live(), isTaking = st == Status::Recording && !live, isCalculating = st == Status::Detecting, isPlaying = plugin_->isPlaying();

    // Arc: recording time up to 2 minutes, progress, position while listening, level in live mode
    float way = 0;
    if (isTaking) way = (float)(plugin_->recordingSeconds() / MelodyPlugin::kMaxSeconds);
    else if (live) way = level_;
    else if (isCalculating) way = plugin_->progress();
    else if (isPlaying) { const auto m = plugin_->melody(); if (!m->notes.empty()) way = (float)(plugin_->playSecond() / std::max(0.1, m->notes.back().finish)); }
    way = std::clamp(way, 0.f, 1.f);
    const float x = DX, y = DY, fromWhere = 135, spanWidth = 270;
    if (isTaking || live) glow(z, x, y, 118, colorOf(0xFF2A24, 0.16f));
    for (int i = 0; i <= 24; ++i) {
        const float w = (fromWhere + spanWidth * i / 24) * 0.0174533f, c = std::cos(w), s = std::sin(w);
        const bool writeVar = i % 6 == 0;
        z->DrawLine({x + 86 * c, y + 86 * s}, {x + (writeVar ? 92 : 89) * c, y + (writeVar ? 92 : 89) * s}, PaintBrush(z, colorOf(0xFFFFFF, writeVar ? 0.55f : 0.22f)), 1.3f);
    }
    arc(z, x, y, 78, fromWhere, fromWhere + spanWidth, 5, colorOf(0x000000));
    arc(z, x, y, 78, fromWhere, fromWhere + spanWidth, 3, colorOf(0x3D1917));
    if (way > 0.004f) {
        const float until = fromWhere + spanWidth * way;
        arc(z, x, y, 78, fromWhere, until, 13, colorOf(0xFF2A24, 0.12f));
        arc(z, x, y, 78, fromWhere, until, 8, colorOf(0xFF2A24, 0.25f));
        arc(z, x, y, 78, fromWhere, until, 4, cRed);
        const float w = until * 0.0174533f;
        z->FillEllipse({{x + 78 * std::cos(w), y + 78 * std::sin(w)}, 4, 4}, PaintBrush(z, colorOf(0xFFFFFF)));
    }

    // The button itself
    const bool on = isActive(Record), overIt = hover_ == Record && on;
    const float low = pressed_ == Record ? 1.5f : 0;
    glow(z, x, y + 10, 80, colorOf(0x000000, 0.8f));
    z->FillEllipse({{x, y}, 65, 65}, PaintBrush(z, colorOf(0x050506)));
    ball(z, x, y + low, 62, colorOf(0x4A4A50), colorOf(0x131315));
    z->FillEllipse({{x, y + low}, 47, 47}, PaintBrush(z, colorOf(0x050506)));
    if (on) {
        glow(z, x, y + low, 62, colorOf(0xFF2A24, overIt || isTaking ? 0.55f : 0.30f));
        ball(z, x, y + low, 42, colorOf(overIt || isTaking ? 0xFF7468 : 0xFF5148), colorOf(isTaking ? 0xEA1A17 : 0xBC0F0F));
    } else ball(z, x, y + low, 42, colorOf(0x3A2828), colorOf(0x1C1212));
    const D2D1_COLOR_F ws = on ? colorOf(0xFFFFFF) : cOff;
    if (isTaking) z->FillRoundedRectangle({box(x - 12, y - 12 + low, 24, 24), 3, 3}, PaintBrush(z, ws));
    else {
        // Microphone
        const float my = y + low - 3;
        z->FillRoundedRectangle({box(x - 7, my - 18, 14, 25), 7, 7}, PaintBrush(z, ws));
        arc(z, x, my, 13, 0, 180, 2.6f, ws);
        z->DrawLine({x, my + 13}, {x, my + 20}, PaintBrush(z, ws), 2.6f);
        z->DrawLine({x - 7, my + 20.5f}, {x + 7, my + 20.5f}, PaintBrush(z, ws), 2.6f);
    }
    text(z, isTaking ? L"Stop" : L"Record", fChoice_, box(x - 70, y + 74, 140, 22), on ? cText : cOff);

    const auto roundButton = [&](int id, float mx, const wchar_t* name, bool running) {
        const bool works = isActive(id), mouse = hover_ == id && works;
        const float t = pressed_ == id ? 1.5f : 0;
        if (running) {
            glow(z, mx, DY, 58, colorOf(0xFF2A24, 0.35f));
            z->DrawEllipse({{mx, DY}, 39, 39}, PaintBrush(z, colorOf(0xFF2A24, 0.3f)), 7);
        } else glow(z, mx, DY + 6, 48, colorOf(0x000000, 0.7f));
        z->DrawEllipse({{mx, DY}, 39, 39}, PaintBrush(z, running || mouse ? cRed : works ? colorOf(0x7E2420) : colorOf(0x2B2B30)), 2.4f);
        z->FillEllipse({{mx, DY}, 34, 34}, PaintBrush(z, colorOf(0x050506)));
        ball(z, mx, DY + t, 32, colorOf(mouse ? 0x5A5A61 : 0x45454B), colorOf(0x141416));
        const D2D1_COLOR_F c = !works ? cOff : running ? cLightRed : cText;
        PaintBrush p(z, c);
        const float my = DY + t;
        if (running) z->FillRoundedRectangle({box(mx - 8, my - 8, 16, 16), 2, 2}, p);
        else if (id == Live) {
            static constexpr float kHeights[] = {5, 11, 7, 12, 6};   // wave: the sound goes straight out
            for (int a = 0; a < 5; ++a) z->FillRoundedRectangle({box(mx - 11.2f + a * 5, my - kHeights[a], 2.4f, 2 * kHeights[a]), 1.2f, 1.2f}, p);
        } else polyline(z, 0, c, [&](ID2D1GeometrySink* q) {
            q->BeginFigure({mx - 7, my - 11}, D2D1_FIGURE_BEGIN_FILLED);
            q->AddLine({mx + 12, my});
            q->AddLine({mx - 7, my + 11});
            q->EndFigure(D2D1_FIGURE_END_CLOSED);
        });
        text(z, running ? L"Stop" : name, fChoice_, box(mx - 50, DY + 50, 100, 22), works ? cText : cOff);
    };
    roundButton(Live, LX, L"Live", live);
    roundButton(Listen, RX, L"Listen", isPlaying);
}

// Right plate: drag out or save the notes
void PluginWindow::noteField(ID2D1RenderTarget* z) {
    text(z, L"Notes", fChoice_, {kDragField.left, 480, kDragField.right, 506}, cText);
    const bool on = isActive(DragNotes), overIt = hover_ == DragNotes && on;
    const D2D1_RECT_F r = kDragField;
    if (on) {
        z->FillRoundedRectangle({{r.left - 4, r.top - 4, r.right + 4, r.bottom + 4}, 12, 12}, PaintBrush(z, colorOf(0xFF2A24, overIt ? 0.4f : 0.2f)));
        gradient(z, r, 8, colorOf(overIt ? 0xFF7468 : 0xFF5148), colorOf(overIt ? 0xFF2A24 : 0xDC1512));
        // Small picture of the melody: exactly this is dragged
        const auto m = plugin_->melody();
        int low = 127, high = 0;
        for (auto& n : m->notes) low = std::min(low, n.noteNumber), high = std::max(high, n.noteNumber);
        const double beginAt = m->notes.front().start, seconds = std::max(0.2, m->notes.back().finish - beginAt);
        const float px = r.left + 16, pb = r.right - r.left - 32, py = r.top + 14, each = std::min(6.f, 48.f / (high - low + 1));
        const float upper = py + (52 - each * (high - low + 1)) / 2;
        PaintBrush p(z, cInk);
        for (auto& n : m->notes) {
            const float a = px + (float)((n.start - beginAt) / seconds) * pb, b = px + (float)((n.finish - beginAt) / seconds) * pb;
            z->FillRectangle({a, upper + (high - n.noteNumber) * each, std::max(a + 1.5f, b - 1), upper + (high - n.noteNumber + 1) * each - 0.6f}, p);
        }
    } else {
        z->FillRoundedRectangle({r, 8, 8}, PaintBrush(z, colorOf(0x1A0B0A, 0.75f)));
        z->DrawRoundedRectangle({{r.left + .5f, r.top + .5f, r.right - .5f, r.bottom - .5f}, 8, 8}, PaintBrush(z, colorOf(0xFFFFFF, 0.08f)), 1);
    }
    const D2D1_COLOR_F c = on ? cInk : colorOf(0x9A8280);
    const float mx = (r.left + r.right) / 2, my = on ? r.bottom - 24 : (r.top + r.bottom) / 2;
    PaintBrush g(z, c);
    for (int a = 0; a < 6; ++a) z->FillEllipse({{mx - 48 + 6 * (a % 2), my - 6 + 6.f * (a / 2)}, 1.8f, 1.8f}, g);
    text(z, L"Drag notes", fButton_, box(mx - 30, my - 14, 116, 28), c);
    switchButton(z, kSave, L"Save MIDI", Save, false);
}

// Bar as in the design: single strokes, green, yellow, orange, red, white stroke at the loudest moment
void PluginWindow::levelMeter(ID2D1RenderTarget* z) {
    constexpr float mx = 932, mb = 20, each = 5, MH = 350;
    constexpr int number = (int)(MH / each);
    const auto previous = z->GetAntialiasMode();
    z->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    PaintBrush green(z, colorOf(0x08A00A)), yellow(z, colorOf(0xAAA31B)), orange(z, colorOf(0xB4692A)), red(z, colorOf(0xD01807)),
        greenOff(z, colorOf(0x0E2412)), yellowOff(z, colorOf(0x27260F)), orangeOff(z, colorOf(0x2A1D12)), redOff(z, colorOf(0x3A1A16)), white(z, colorOf(0xFFFFFF)),
        stroke(z, colorOf(0x8A8A92));
    const int on = (int)std::lround(level_ * number), hold = (int)std::lround(hold_ * number);
    for (int i = 0; i < number; ++i) {
        const float w = (i + 0.5f) / number;
        const bool bright = i < on;
        PaintBrush& p = w < .505f ? (bright ? green : greenOff) : w < .76f ? (bright ? yellow : yellowOff) : w < .84f ? (bright ? orange : orangeOff) : bright ? red : redOff;
        z->FillRectangle(box(mx, BY + MH - (i + 1) * each + 1, mb, 3), p);
        if (i == hold - 1 && hold > 1) z->FillRectangle(box(mx, BY + MH - (i + 1) * each + 1, mb, 2), white);
    }
    for (float w : {0.f, .1263f, .2525f, .3788f, .505f, .6325f, .76f, .84f, .93f}) z->FillRectangle(box(mx + mb + 6, BY + MH - 2 - w * (MH - 2), 4, 2), stroke);
    z->SetAntialiasMode(previous);
    text(z, L"Mic", fTiny_, {kMeterGlass.left, 430, kMeterGlass.right, 454}, cQuiet);
}

void PluginWindow::panelBackground(ID2D1RenderTarget* z, D2D1_RECT_F r) {
    for (float w : {14.f, 9.f, 4.f}) z->FillRoundedRectangle({{r.left - w, r.top - w + 4, r.right + w, r.bottom + w + 4}, 10 + w, 10 + w}, PaintBrush(z, colorOf(0x000000, 0.22f)));
    gradient(z, r, 10, colorOf(0x26262A), colorOf(0x19191C));
    z->DrawRoundedRectangle({r, 10, 10}, PaintBrush(z, colorOf(0xFF2A24, 0.55f)), 1);
}

void PluginWindow::keyPanel(ID2D1RenderTarget* z) {
    static const wchar_t* const kBelow[] = {nullptr, L"Db", nullptr, L"Eb", nullptr, nullptr, L"Gb", nullptr, L"Ab", nullptr, L"Bb", nullptr};
    panelBackground(z, kKeyPanel);
    for (int k = 0; k <= kKeyCustom; ++k) {
        const std::string n = keyName(k);
        const bool whole = k == kKeyOff || k == kKeyCustom;
        switchButton(z, keyBox(k), widen(whole ? n : n.substr(0, n.find(' '))), KeyFirst + k, plugin_->key() == k, whole ? nullptr : kBelow[(k - 1) % 12]);
    }
    text(z, L"Wrong notes move to the nearest note that fits.\nWith “Custom” you click the allowed notes yourself.", fParagraph_,
         box(kKeyPanel.left + 212, kKeyPanel.top + 14, 476, 42), cQuiet);
    text(z, L"Major", fText_, box(kKeyPanel.left + 16, kKeyPanel.top + 76, 56, 46), cText);
    text(z, L"Minor", fText_, box(kKeyPanel.left + 16, kKeyPanel.top + 130, 56, 46), cText);
    text(z, L"Not sure which key? Click “Find key”.", fLine_, box(kKeyPanel.left + 16, kKeyPanel.top + 186, 500, 28), cQuiet);
}

void PluginWindow::finderPanel(ID2D1RenderTarget* z) {
    const float fx = kFinderPanel.left, fy = kFinderPanel.top;
    panelBackground(z, kFinderPanel);
    z->DrawLine({fx + 350, fy + 18}, {fx + 350, fy + 186}, PaintBrush(z, colorOf(0xFFFFFF, 0.12f)), 1);
    const auto listening = plugin_->listening();
    const bool isHearing = listening == MelodyPlugin::SongListening::Hearing, isCalculating = listening == MelodyPlugin::SongListening::Calculating;
    const auto column = [&](bool song, const KeySuggestion& v, const wchar_t* heading, const wchar_t* emptyText) {
        const float x = fx + (song ? 368 : 20);
        text(z, heading, fButton_, box(x, fy + 12, 310, 26), cText);
        if (!v.keys[0]) { text(z, emptyText, fParagraph_, box(x, fy + 42, 314, 80), cQuiet); return; }
        text(z, v.certain ? L"Good match:" : L"Not clear, most likely:", fLine_, box(x, fy + 38, 310, 20), v.certain ? cQuiet : cWarn);
        for (int i = 0; i < 3; ++i) switchButton(z, suggestionBox(song, i), widen(keyName(v.keys[i])), KeyFirst + v.keys[i], plugin_->key() == v.keys[i]);
        text(z, L"The first two contain the same notes.", fLine_, box(x, fy + 102, 314, 22), cQuiet);
    };
    column(false, plugin_->melodySuggestion(), L"From your melody", L"Record a melody first. The longer it is, the better the suggestion.");
    if (isHearing || isCalculating) {
        const float x = fx + 368;
        text(z, L"From your song", fButton_, box(x, fy + 12, 310, 26), cText);
        const bool silent = isHearing && plugin_->heardSeconds() < 0.1;
        wchar_t t[96];
        swprintf(t, 96, L"Listening: %d of 30 seconds", (int)plugin_->heardSeconds());
        text(z, isCalculating ? L"Calculating the key" : silent ? L"Play your song now." : t, fParagraph_, box(x, fy + 42, 314, 24), silent ? cWarn : cText);
        z->FillRoundedRectangle({box(x, fy + 78, 310, 6), 3, 3}, PaintBrush(z, colorOf(0x000000, 0.6f)));
        z->FillRoundedRectangle({box(x, fy + 78, 6 + 304 * (float)std::min(1.0, plugin_->heardSeconds() / MelodyPlugin::kListenSeconds), 6), 3, 3}, PaintBrush(z, cRed));
    } else column(true, MelodyPlugin::songSuggestion(), L"From your song", L"Click “Hear song” and play your song. This takes 30 seconds.");
    switchButton(z, kSongButton, isHearing ? L"Done" : L"Hear song", HearSong, false);
    text(z, L"VoiceMidi hears the mixer track it is on. For the whole song, also load VoiceMidi on the master track.",
         fParagraph_, box(fx + 20, fy + 198, 662, 40), cQuiet);
}

void PluginWindow::toneRange(int& low, int& high) const {
    if (plugin_->live()) { low = liveLow_; high = liveHigh_; return; }
    const auto m = plugin_->melody();
    if (m->notes.empty() || plugin_->status() != Status::Ready) { low = 58; high = 75; return; }
    low = 127, high = 0;
    for (auto& n : m->notes) low = std::min(low, n.noteNumber), high = std::max(high, n.noteNumber);
    // Show at least one and a half octaves, so that small melodies don't look huge
    low -= 2; high += 2;
    while (high - low + 1 < 18) { ++high; if (high - low + 1 < 18) --low; }
}

// Keyboard on the left and rows; with a key set, the allowed notes glow
void PluginWindow::grid(ID2D1RenderTarget* z, int low, int high, float pitchHeight) {
    const float rh = pitchHeight / (high - low + 1), upper = BY + HEADER;
    const bool custom = plugin_->key() == kKeyCustom, key = custom || plugin_->key() != kKeyOff;
    const uint16_t mask = custom ? plugin_->custom() : plugin_->mask();
    PaintBrush pRow(z, cRow), pOn(z, colorOf(0x3A1616)), pBar(z, colorOf(0xFFFFFF, 0.18f)), pBright(z, colorOf(0xDFDAD9)), pDark(z, colorOf(0x1B1B1E)),
        pMatt(z, colorOf(0x0B0B0D, 0.62f)), pPoint(z, cRed), pHover(z, colorOf(0xFFFFFF, 0.08f));
    for (int t = low; t <= high; ++t) {
        const float yy = upper + (high - t) * rh;
        const bool placed = key && allowed(mask, t);
        if (placed) z->FillRectangle(box(BX, yy, BB, rh - 1), pOn);
        else if (!key && !black(t)) z->FillRectangle(box(BX, yy, BB, rh), pRow);
        z->FillRectangle(box(BX - 40, yy + 0.5f, 34, rh - 1), pBright);
        if (black(t)) z->FillRectangle(box(BX - 40, yy + 0.5f, 22, rh - 1), pDark);
        if (key && !placed) z->FillRectangle(box(BX - 40, yy + 0.5f, 34, rh - 1), pMatt);
        if (placed) z->FillEllipse({{BX - 12, yy + rh / 2}, 3, 3}, pPoint);
        if (custom && hover_ >= NoteFirst && (hover_ - NoteFirst) % 12 == t % 12) z->FillRectangle(box(BX - 40, yy, BB + 40, rh - 1), pHover);
        if (t % 12 == 0) {
            z->DrawLine({BX, yy + rh}, {BX + BB, yy + rh}, pBar, 1);
            text(z, widen(noteName(t)), fTiny_, box(BX - 76, yy + rh / 2 - 9, 34, 18), cQuiet);
        }
    }
}

void PluginWindow::note(ID2D1RenderTarget* z, float a, float upper, float b, float lower, bool isSounding) {
    z->FillRoundedRectangle({{a - 2.5f, upper - 2.5f, b + 2.5f, lower + 2.5f}, 5, 5}, PaintBrush(z, isSounding ? colorOf(0xFFFFFF, 0.22f) : colorOf(0xFF2A24, 0.16f)));
    z->FillRoundedRectangle({{a, upper, b, lower}, 3, 3}, PaintBrush(z, isSounding ? colorOf(0xFFFFFF) : cRed));
}

void PluginWindow::livePicture(ID2D1RenderTarget* z) {
    constexpr double window = 8;   // seconds
    const double nowTime = plugin_->liveSeconds(), beginAt = std::max(0.0, nowTime - window);
    const int number = plugin_->liveCount();
    for (int i = std::max(0, number - 60); i < number; ++i) {
        const int t = plugin_->liveNote(i).tone;
        liveLow_ = std::min(liveLow_, std::max(0, t - 2));
        liveHigh_ = std::max(liveHigh_, std::min(127, t + 2));
    }
    const float pitchHeight = BH - HEADER - LIVE_FOOTER, rh = pitchHeight / (liveHigh_ - liveLow_ + 1), upper = BY + HEADER;
    grid(z, liveLow_, liveHigh_, pitchHeight);
    auto x = [&](double s) { return BX + 8 + (float)((s - beginAt) / window) * (BB - 16); };
    z->PushAxisAlignedClip(box(BX, upper, BB, pitchHeight), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    for (int i = std::max(0, number - 120); i < number; ++i) {
        const auto& n = plugin_->liveNote(i);
        const double off = n.off < 0 ? nowTime : n.off.load();
        if (off < beginAt) continue;
        const float yy = upper + (liveHigh_ - n.tone) * rh, a = x(n.on), b = std::max(a + 3, x(off) - 1);
        note(z, a, yy + 1, b, yy + rh - 1, n.off < 0);
    }
    z->DrawLine({x(nowTime), upper}, {x(nowTime), upper + pitchHeight}, PaintBrush(z, colorOf(0xFFFFFF, 0.35f)), 1);
    z->PopAxisAlignedClip();
    if (const int t = plugin_->liveTone(); t >= 0) {
        const D2D1_RECT_F r = box(BX + BB - 108, upper + 14, 90, 54);
        z->FillRoundedRectangle({r, 8, 8}, PaintBrush(z, colorOf(0x0B0B0D, 0.88f)));
        z->DrawRoundedRectangle({r, 8, 8}, PaintBrush(z, colorOf(0xFF2A24, 0.6f)), 1);
        text(z, widen(noteName(t)), fBig_, r, cLightRed);
    }
    // How the sound gets into the instrument
    z->FillRectangle(box(BX, BY + BH - LIVE_FOOTER, BB, LIVE_FOOTER), PaintBrush(z, colorOf(0x212125)));
    text(z, L"To play an instrument, open the gear at the top left of both plugin windows.\n"
            L"Here: MIDI output port 1. In the instrument, e.g. Analog Lab: MIDI input port 1.",
         fParagraph_, box(BX + 14, BY + BH - LIVE_FOOTER + 11, 590, 42), cText);
    switchButton(z, kTestButton, L"Send test notes", TestNotes, false);
}

void PluginWindow::stage(ID2D1RenderTarget* z) {
    const Status st = plugin_->status();
    z->FillRectangle(box(BX, BY, BB, BH), PaintBrush(z, cStage));
    const float middle = BY + BH / 2;

    if (st == Status::Ready) { notesPicture(z); return; }
    if (plugin_->live()) { livePicture(z); return; }
    if (st == Status::Recording) {
        plugin_->getEnvelope(envelope_);
        text(z, timePoint(plugin_->recordingSeconds()), fBig_, box(BX, BY + 18, BB, 44), cText);
        constexpr int bar = 155;
        const int each = 5, n = (int)envelope_.size() / each, beginAt = std::max(0, n - bar);
        z->DrawLine({BX + 10, middle + 20}, {BX + BB - 10, middle + 20}, PaintBrush(z, colorOf(0xFF2A24, 0.3f)), 1);
        for (int i = beginAt; i < n; ++i) {
            float s = 0;
            for (int k = 0; k < each; ++k) s = std::max(s, envelope_[i * each + k]);
            const float h = 126 * std::clamp((20 * std::log10(s + 1e-5f) + 54) / 54, 0.f, 1.f), x = BX + 10 + (i - beginAt) * 5;
            if (h <= 1) continue;
            // New parts glow, older ones turn gray
            const float fresh = std::clamp(1 - (n - 1 - i) / 70.f, 0.f, 1.f);
            const D2D1_COLOR_F c{0.42f + fresh * (1 - 0.42f), 0.41f + fresh * (0.165f - 0.41f), 0.44f + fresh * (0.141f - 0.44f), 1};
            if (fresh > 0.5f) z->FillRoundedRectangle({box(x - 1.5f, middle + 18 - h, 6, 2 * h + 4), 3, 3}, PaintBrush(z, colorOf(0xFF2A24, 0.22f * fresh)));
            z->FillRoundedRectangle({box(x, middle + 20 - h, 3, 2 * h), 1.5f, 1.5f}, PaintBrush(z, c));
        }
        return;
    }
    if (st == Status::Detecting) {
        text(z, L"Detecting notes", fCenter_, box(BX, middle - 44, BB, 30), cText);
        z->FillRoundedRectangle({box(BX + BB / 2 - 130, middle, 260, 6), 3, 3}, PaintBrush(z, colorOf(0x2C2C31)));
        z->FillRoundedRectangle({box(BX + BB / 2 - 130, middle, 6 + 254 * plugin_->progress(), 6), 3, 3}, PaintBrush(z, cRed));
        return;
    }
    if (st == Status::Error) {
        text(z, L"The note detection could not start.", fCenter_, box(BX, middle - 50, BB, 30), cText);
        text(z, widen(plugin_->errorText()), fTiny_, box(BX + 20, middle - 14, BB - 40, 24), cQuiet);
        text(z, L"Copy the whole “VoiceMidi.vst3” folder again.", fCenter_, box(BX, middle + 18, BB, 30), cQuiet);
        return;
    }
    if (st == Status::NoNotes) {
        text(z, L"No melody could be heard in this recording.", fCenter_, box(BX, middle - 40, BB, 30), cText);
        text(z, L"Move closer to the microphone and hum each note a little longer.", fCenter_, box(BX, middle - 6, BB, 30), cQuiet);
        return;
    }
    if (plugin_->key() == kKeyCustom) {
        // Without a melody, only the notes to choose from
        int low, high;
        toneRange(low, high);
        grid(z, low, high, BH - HEADER);
        return;
    }
    const wchar_t* const steps[] = {L"Choose your microphone as the input of this mixer track.",
                                       L"Click “Record” and hum your melody.",
                                       L"Click “Stop” and drag the notes into the piano roll."};
    for (int i = 0; i < 3; ++i) {
        const float y = middle - 72 + i * 52, sx = BX + 166;   // center of the whole display
        z->DrawEllipse({{sx, y + 16}, 14, 14}, PaintBrush(z, colorOf(0xFF2A24, 0.25f)), 5);
        z->DrawEllipse({{sx, y + 16}, 14, 14}, PaintBrush(z, cRed), 1.6f);
        text(z, std::to_wstring(i + 1), fCenter_, box(sx - 14, y + 1, 28, 30), cText);
        text(z, steps[i], fText_, box(sx + 32, y, 520, 32), cText);
    }
}

void PluginWindow::notesPicture(ID2D1RenderTarget* z) {
    const auto m = plugin_->melody();
    const Timing timing = plugin_->timing();
    if (m->notes.empty()) return;
    int low, high;
    toneRange(low, high);
    constexpr float head = HEADER;
    const float rh = (BH - head) / (high - low + 1), upper = BY + head;
    auto y = [&](double tone) { return upper + (float)(high - tone) * rh; };   // upper edge of the row

    const double null = zeroPoint(*m, timing), finish = m->notes.back().finish, quarter = 60.0 / timing.tempo;
    const double seconds = std::max(finish - null + 0.15, 4 * quarter);
    auto x = [&](double s) { return BX + 8 + (float)((s - null) / seconds) * (BB - 16); };

    PaintBrush pLine(z, colorOf(0xFFFFFF, 0.05f)), pBar(z, colorOf(0xFFFFFF, 0.18f)), pNote(z, cRed), pPlay(z, colorOf(0xFFFFFF)), pCurve(z, colorOf(0xFFFFFF, 0.92f));
    grid(z, low, high, BH - head);
    // Beats and bars in the tempo of the project
    const double perBar = 4.0 * timing.numerator / timing.denominator, beat = 4.0 / timing.denominator;
    const float pxBeat = (float)(beat * quarter / seconds) * (BB - 16);
    const int beatsPerBar = std::max(1, (int)std::lround(perBar / beat));
    int lastCount = -100;
    for (int i = 0; i * beat * quarter <= seconds && i < 4000; ++i) {
        const bool unity = i % beatsPerBar == 0;
        if (!unity && pxBeat < 7) continue;
        const float xx = x(null + i * beat * quarter);
        if (xx > BX + BB) break;
        z->DrawLine({xx, upper}, {xx, BY + BH}, unity ? pBar : pLine, 1);
        if (unity && xx - lastCount > 26 && xx < BX + BB - 26) {
            text(z, std::to_wstring(i / beatsPerBar + 1), fTiny_, box(xx - 13, BY + 2, 26, 18), cQuiet);
            lastCount = (int)xx;
        }
    }
    z->PushAxisAlignedClip(box(BX, upper, BB, BH - head), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    const double position = plugin_->isPlaying() ? plugin_->playSecond() : -1;
    for (auto& n : m->notes) {
        const float a = x(n.start), b = std::max(a + 3, x(n.finish) - 1), yy = y(n.noteNumber);
        note(z, a, yy + 1, b, yy + rh - 1, position >= n.start && position < n.finish);
    }
    // Sung line: shows where the voice really was; dark edge, so that it stays readable on the notes
    PaintBrush pEdge(z, colorOf(0x2A0000, 0.55f));
    for (int passNumber = 0; passNumber < 2; ++passNumber)
        for (size_t i = 1; i < m->curve.size(); ++i) {
            const float a = m->curve[i - 1], b = m->curve[i];
            if (a <= 0 || b <= 0 || std::abs(a - b) > 1.5f) continue;
            z->DrawLine({x((i - 1) * m->curveStep), y(a - m->detuning) + rh / 2}, {x(i * m->curveStep), y(b - m->detuning) + rh / 2},
                        passNumber ? pCurve : pEdge, passNumber ? 1.5f : 3.6f);
        }
    // Note names last, on their own background, so that the line doesn't cross them out
    for (auto& n : m->notes) {
        const float a = x(n.start), b = x(n.finish) - 1, yy = y(n.noteNumber);
        if (b - a < 34 || rh <= 13) continue;
        const std::string name = noteName(n.noteNumber);
        const bool isSounding = position >= n.start && position < n.finish;
        z->FillRectangle({a + 2, yy + 2, a + 9 + 7.5f * name.size(), yy + rh - 2}, isSounding ? pPlay : pNote);
        text(z, widen(name), fNote_, {a + 6, yy, b, yy + rh}, cInk);
    }
    if (position >= 0) z->DrawLine({x(position), upper}, {x(position), BY + BH}, PaintBrush(z, cText), 1.5f);
    z->PopAxisAlignedClip();
}
