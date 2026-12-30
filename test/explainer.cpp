// Demonstrates the real plugin invisibly and writes every frame to ffmpeg.
// explainer <plugin DLL> <ffmpeg.exe> <target.mkv>; the hummed melody is the artificial test melody
#include "host.h"
#include <algorithm>
#include <gdiplus.h>

constexpr int FB = 1000, FH = 800, VIEW_HEIGHT = 720, FPS = 15;
static HWND f;
static FILE* off;
static HDC dc;
static void* points;
static double zx = 640, zy = 420;       // mouse pointer
static bool mouseDown = false;
static int step = 0;
static const wchar_t* caption = L"";
static double ring = 9;                 // seconds since the last click
static double panel = 0;                // piano roll shown, 0 to 1
static bool dropped = false, onHook = false;
static std::vector<Note> notes;
static const std::vector<float>* sourceData;
static size_t position = 0;
static double rate = 48000, rest = 0;
static ULONGLONG tick0 = 0;
static int pictures = 0;

static Gdiplus::GraphicsPath* roundedRect(float x, float y, float b, float h, float r) {
    auto* p = new Gdiplus::GraphicsPath;
    p->AddArc(x, y, 2 * r, 2 * r, 180, 90); p->AddArc(x + b - 2 * r, y, 2 * r, 2 * r, 270, 90);
    p->AddArc(x + b - 2 * r, y + h - 2 * r, 2 * r, 2 * r, 0, 90); p->AddArc(x, y + h - 2 * r, 2 * r, 2 * r, 90, 90);
    p->CloseFigure();
    return p;
}
static void fillShape(Gdiplus::Graphics& g, float x, float y, float b, float h, float r, Gdiplus::Color c) {
    auto* p = roundedRect(x, y, b, h, r);
    Gdiplus::SolidBrush q(c);
    g.FillPath(&q, p);
    delete p;
}
static void writeText(Gdiplus::Graphics& g, const wchar_t* t, float x, float y, float gr, Gdiplus::Color c, bool middle = false) {
    Gdiplus::FontFamily fam(L"Bahnschrift");
    Gdiplus::Font s(&fam, gr, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush q(c);
    Gdiplus::StringFormat m;
    m.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    if (middle) m.SetAlignment(Gdiplus::StringAlignmentCenter);
    g.DrawString(t, -1, &s, Gdiplus::PointF(x, y), &m, &q);
}
static void melody(Gdiplus::Graphics& g, float x, float y, float b, float row, int high, Gdiplus::Color c) {
    if (notes.empty()) return;
    const double beginAt = notes.front().start, seconds = notes.back().finish - beginAt;
    for (auto& n : notes)
        fillShape(g, x + (float)((n.start - beginAt) / seconds) * b, y + (high - n.noteNumber) * row + 1, std::max(4.f, (float)((n.finish - n.start) / seconds) * b - 2), row - 2, std::min(3.f, row / 2 - 1), c);
}

static void oneFrame() {
    // Feed the sound in real time
    rest += rate / FPS;
    for (; rest >= BL; rest -= BL) {
        if (sourceData && position < sourceData->size()) { block(&(*sourceData)[position], (int)std::min<size_t>(BL, sourceData->size() - position)); position += BL; }
        else block(nullptr, 0);
    }
    const ULONGLONG expected = tick0 + (ULONGLONG)(++pictures * 1000.0 / FPS), nowTime = GetTickCount64();
    waitFor(expected > nowTime ? (int)(expected - nowTime) : 1);
    const LPARAM l = MAKELPARAM((int)zx, (int)zy);
    if (!onHook) SendMessageW(f, WM_MOUSEMOVE, mouseDown ? MK_LBUTTON : 0, l);
    PatBlt(dc, 0, 0, FB, FH, BLACKNESS);
    SendMessageW(f, WM_PRINTCLIENT, (WPARAM)dc, PRF_CLIENT);
    GdiFlush();
    {
        Gdiplus::Bitmap area(FB, FH, FB * 4, PixelFormat32bppRGB, (BYTE*)points);
        Gdiplus::Graphics g(&area);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
        const Gdiplus::Color red(255, 0xFF, 0x2A, 0x24), white(255, 0xF4, 0xEF, 0xED);
        if (panel > 0) {
            const float px = 120, py = 84 - 24 * (float)(1 - panel), pb = 700, ph = 360;
            const BYTE a = (BYTE)(255 * panel);
            Gdiplus::SolidBrush dark(Gdiplus::Color((BYTE)(130 * panel), 0, 0, 0));
            g.FillRectangle(&dark, 24, 64, 884, 398);
            fillShape(g, px - 1, py - 1, pb + 2, ph + 2, 9, Gdiplus::Color(a, 0x5A, 0x62, 0x6A));
            fillShape(g, px, py, pb, ph, 8, Gdiplus::Color(a, 0x24, 0x2A, 0x30));
            writeText(g, L"Piano roll in your music program", px + 16, py + 19, 17, Gdiplus::Color(a, 0xDD, 0xE2, 0xE6));
            const float upper = py + 38, rh = (ph - 38) / 18;
            for (int i = 0; i < 18; ++i) {
                const int k = (75 - i) % 12;
                const bool s = k == 1 || k == 3 || k == 6 || k == 8 || k == 10;
                Gdiplus::SolidBrush t(Gdiplus::Color(a, s ? 0x22 : 0xD5, s ? 0x26 : 0xD9, s ? 0x2A : 0xDC)), r(Gdiplus::Color(a, s ? 0x2B : 0x33, s ? 0x32 : 0x3B, s ? 0x38 : 0x42));
                g.FillRectangle(&t, px + 1, upper + i * rh, 44.f, rh - 1);
                g.FillRectangle(&r, px + 46, upper + i * rh, pb - 47, rh - 1);
            }
            Gdiplus::Pen line(Gdiplus::Color((BYTE)(a / 4), 255, 255, 255));
            for (int i = 1; i < 16; ++i) g.DrawLine(&line, px + 46 + i * 41.f, upper, px + 46 + i * 41.f, py + ph - 2);
            if (dropped) melody(g, px + 60, upper, pb - 90, rh, 75, Gdiplus::Color(a, 0xFF, 0x5A, 0x50));
        }
        if (onHook) {
            fillShape(g, (float)zx + 14, (float)zy + 16, 190, 66, 8, Gdiplus::Color(225, 0xDC, 0x15, 0x12));
            melody(g, (float)zx + 26, (float)zy + 24, 166, 5, 70, Gdiplus::Color(255, 0x24, 0, 0));
        }
        // Line with the explanation
        Gdiplus::SolidBrush strip(Gdiplus::Color(255, 0x0C, 0x0C, 0x0E)), rp(red);
        g.FillRectangle(&strip, 0, VIEW_HEIGHT, FB, FH - VIEW_HEIGHT);
        if (step) {
            g.FillEllipse(&rp, 34.f, VIEW_HEIGHT + 20.f, 40.f, 40.f);
            const wchar_t n[] = {(wchar_t)(L'0' + step), 0};
            writeText(g, n, 54, VIEW_HEIGHT + 41.5f, 24, Gdiplus::Color(255, 255, 255, 255), true);
            writeText(g, caption, 88, VIEW_HEIGHT + 41.5f, 29, white);
        } else writeText(g, caption, FB / 2.f, VIEW_HEIGHT + 41.5f, 29, white, true);
        // Mouse pointer
        if (ring < 0.5) {
            Gdiplus::Pen p(Gdiplus::Color((BYTE)(220 * (1 - ring / 0.5)), 255, 255, 255), 3);
            const float r = 10 + 44 * (float)ring;
            g.DrawEllipse(&p, (float)zx - r, (float)zy - r, 2 * r, 2 * r);
        }
        ring += 1.0 / FPS;
        const Gdiplus::PointF pf[] = {{0, 0}, {0, 25}, {6, 19.5f}, {10, 29}, {14.5f, 27}, {10.5f, 17.8f}, {18.5f, 17.5f}};
        Gdiplus::PointF q[7];
        for (int i = 0; i < 7; ++i) q[i] = {(float)zx + pf[i].X * 1.15f, (float)zy + pf[i].Y * 1.15f};
        Gdiplus::SolidBrush w(Gdiplus::Color(255, 255, 255, 255));
        Gdiplus::Pen edge(Gdiplus::Color(255, 0, 0, 0), 2);
        edge.SetLineJoin(Gdiplus::LineJoinRound);
        g.FillPolygon(&w, q, 7);
        g.DrawPolygon(&edge, q, 7);
    }
    fwrite(points, 4, FB * FH, off);
}
static void holdFor(double s) { for (int i = 0; i < s * FPS; ++i) oneFrame(); }
static void moveTo(double x, double y, double s = 0.7) {
    const double ax = zx, ay = zy;
    const int n = std::max(1, (int)(s * FPS));
    for (int i = 1; i <= n; ++i) { const double t = (double)i / n, w = t * t * (3 - 2 * t); zx = ax + (x - ax) * w; zy = ay + (y - ay) * w; oneFrame(); }
}
static void clickHere() {
    ring = 0; mouseDown = true;
    const LPARAM l = MAKELPARAM((int)zx, (int)zy);
    SendMessageW(f, WM_LBUTTONDOWN, MK_LBUTTON, l);
    oneFrame(); oneFrame();
    mouseDown = false;
    SendMessageW(f, WM_LBUTTONUP, 0, l);
}
static HRESULT WINAPI showDrag(IDataObject*, IDropSource*, DWORD, DWORD* w) {
    onHook = true;
    for (int i = 1; i <= 6; ++i) { panel = i / 6.0; zx -= 6; zy -= 5; oneFrame(); }
    moveTo(300, 210, 1.3);
    holdFor(0.3);
    onHook = false; dropped = true; ring = 0;
    *w = DROPEFFECT_COPY;
    return DRAGDROP_S_DROP;
}

int wmain(int c, wchar_t** v) {
    if (c < 4) return 2;
    ULONG_PTR gp;
    Gdiplus::GdiplusStartupInput gi;
    Gdiplus::GdiplusStartup(&gp, &gi, nullptr);
    HMODULE dll = LoadLibraryW(v[1]);
    if (!dll) return 1;
    if (auto init = (bool (*)())(void*)GetProcAddress(dll, "InitDll")) init();
    IPluginFactory* factory = ((IPluginFactory* (*)())(void*)GetProcAddress(dll, "GetPluginFactory"))();
    PClassInfo ci;
    factory->getClassInfo(0, &ci);
    HostApplication host;
    IComponent* k = nullptr;
    factory->createInstance(ci.cid, IComponent::iid, (void**)&k);
    k->initialize(&host);
    k->queryInterface(IAudioProcessor::iid, (void**)&ap);
    IEditController* st = nullptr;
    k->queryInterface(IEditController::iid, (void**)&st);
    ProcessSetup se{kRealtime, kSample32, BL, rate};
    ap->setupProcessing(se);
    k->setActive(true);
    ap->setProcessing(true);
    context.state = ProcessContext::kTempoValid | ProcessContext::kTimeSigValid;
    context.tempo = 100; context.timeSigNumerator = context.timeSigDenominator = 4; context.sampleRate = rate;
    WNDCLASSW kl{}; kl.lpfnWndProc = DefWindowProcW; kl.lpszClassName = L"InvisibleHost"; kl.hInstance = GetModuleHandleW(nullptr);
    RegisterClassW(&kl);
    HWND parentWindow = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kl.lpszClassName, L"", WS_POPUP, 0, 0, FB, VIEW_HEIGHT, nullptr, nullptr, kl.hInstance, nullptr);
    IPlugView* on = st->createView(ViewType::kEditor);
    if (on->attached(parentWindow, kPlatformTypeHWND) != kResultTrue) return 1;
    f = GetWindow(parentWindow, GW_CHILD);
    redirect(dll, "DoDragDrop", (void*)showDrag);

    BITMAPINFO b{};
    b.bmiHeader = {sizeof(BITMAPINFOHEADER), FB, -FH, 1, 32, BI_RGB};
    dc = CreateCompatibleDC(nullptr);
    SelectObject(dc, CreateDIBSection(dc, &b, DIB_RGB_COLORS, &points, nullptr, 0));
    off = _wpopen((L"\"\"" + std::wstring(v[2]) + L"\" -y -loglevel error -f rawvideo -pix_fmt bgr0 -s 1000x800 -r 15 -i - -c:v libx264rgb -qp 0 -preset ultrafast \"" + v[3] + L"\"\"").c_str(), L"wb");
    if (!off) return 1;

    const Case testCase = cases()[0];
    const auto tone = hum(testCase, rate);
    tick0 = GetTickCount64();
    caption = L"VoiceMidi turns your humming into notes";
    holdFor(1.6);
    step = 1; caption = L"Click Record and hum a melody";
    moveTo(505, 590);
    clickHere();
    sourceData = &tone; position = (size_t)(0.35 * rate);
    moveTo(560, 640, 0.6);
    while (position < tone.size() - (size_t)(0.7 * rate)) oneFrame();
    moveTo(505, 590, 0.4);
    step = 2; caption = L"Click Stop and your notes appear";
    clickHere();
    sourceData = nullptr;
    holdFor(2.4);
    { MemoryStream s; notes = readState(k, &s).notes; }
    printf("Notes %d\n", (int)notes.size());
    step = 3; caption = L"Click Listen to hear the result";
    moveTo(636, 588);
    clickHere();
    holdFor(3.2);
    clickHere();
    step = 4; caption = L"Find key suggests keys, one click sets yours";
    moveTo(170, 662, 0.8);
    clickHere();
    holdFor(1.2);
    moveTo(176, 288, 0.8);
    holdFor(0.3);
    clickHere();
    moveTo(250, 330, 0.4);
    holdFor(1.2);
    step = 5; caption = L"Drag the notes into your piano roll";
    moveTo(850, 590, 0.9);
    holdFor(0.2);
    mouseDown = true; ring = 0;
    SendMessageW(f, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((int)zx, (int)zy));
    oneFrame(); oneFrame();
    zx -= 8; zy -= 6;
    oneFrame();                          // starts the drag
    mouseDown = false;
    moveTo(420, 480, 0.6);
    holdFor(2.0);
    for (int i = 5; i >= 0; --i) { panel = i / 6.0; oneFrame(); }
    dropped = false;
    step = 6; caption = L"Or click Live and play an instrument as you hum";
    moveTo(368, 582, 0.8);
    clickHere();
    sourceData = &tone; position = (size_t)(0.35 * rate);
    moveTo(420, 655, 0.5);
    holdFor(6.2);
    _pclose(off);
    on->removed(); on->release();
    ap->setProcessing(false); k->setActive(false); k->terminate();
    printf("Frames %d, %.1f s\n", pictures, pictures / (double)FPS);
    ExitProcess(0);
}
