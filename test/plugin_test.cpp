// Small invisible music program: loads the finished plugin, uses the buttons and checks the result.
// plugin_test <plugin DLL> <folder for pictures>
#include "host.h"

int wmain(int c, wchar_t** v) {
    if (c < 3) return 2;
    setvbuf(stdout, nullptr, _IONBF, 0);
    const std::wstring target = v[2];
    const double rate = c > 3 ? _wtoi(v[3]) : 48000;
    HMODULE dll = LoadLibraryW(v[1]);
    check(dll, "Plugin can be loaded");
    if (!dll) { printf("Code %lu\n", GetLastError()); return 1; }
    auto init = (bool (*)())(void*)GetProcAddress(dll, "InitDll");
    auto off = (bool (*)())(void*)GetProcAddress(dll, "ExitDll");
    auto obtain = (IPluginFactory* (*)())(void*)GetProcAddress(dll, "GetPluginFactory");
    if (init) init();
    IPluginFactory* factory = obtain();
    PClassInfo ci;
    factory->getClassInfo(0, &ci);
    printf("Name: %s\n", ci.name);
    PFactoryInfo fi;
    factory->getFactoryInfo(&fi);
    check(!strcmp(ci.name, "VoiceMidi") && !strcmp(fi.vendor, "Outsideuni"), "Name VoiceMidi, vendor Outsideuni");
    static const TUID kOldId = INLINE_UID(0x6D3A41C7, 0x52E84B0F, 0x9A1C77D2, 0x0E5B93A4);
    check(!memcmp(ci.cid, kOldId, 16), "Same plugin ID as in 1.0, old projects still open");
    HostApplication host;
    IComponent* k = nullptr;
    factory->createInstance(ci.cid, IComponent::iid, (void**)&k);
    k->initialize(&host);
    k->queryInterface(IAudioProcessor::iid, (void**)&ap);
    IEditController* st = nullptr;
    k->queryInterface(IEditController::iid, (void**)&st);
    check(ap && st, "Audio part and control part exist");
    ProcessSetup se{kRealtime, kSample32, BL, rate};
    ap->setupProcessing(se);
    k->setActive(true);
    ap->setProcessing(true);
    context.state = ProcessContext::kTempoValid | ProcessContext::kTimeSigValid;
    context.tempo = 100; context.timeSigNumerator = context.timeSigDenominator = 4; context.sampleRate = rate;

    WNDCLASSW kl{}; kl.lpfnWndProc = DefWindowProcW; kl.lpszClassName = L"InvisibleHost"; kl.hInstance = GetModuleHandleW(nullptr);
    RegisterClassW(&kl);
    HWND parentWindow = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kl.lpszClassName, L"", WS_POPUP, 0, 0, 1000, 720, nullptr, nullptr, kl.hInstance, nullptr);
    IPlugView* on = st->createView(ViewType::kEditor);
    ViewRect r;
    on->getSize(&r);
    check(r.getWidth() == 1000 && r.getHeight() == 720, "Window has the designed size");
    check(on->attached(parentWindow, kPlatformTypeHWND) == kResultTrue, "Window opens");
    HWND f = GetWindow(parentWindow, GW_CHILD);
    check(f && !IsWindowVisible(f), "Test stays invisible");
    waitFor(100);
    picture(f, target + L"\\1-empty.bmp");
    click(f, 835, 660);   // Save MIDI without notes: may only show a hint
    waitFor(50);

    const Case testCase = cases()[0];
    const auto tone = hum(testCase, rate);
    auto record = [&](bool withPicture) {
        click(f, 500, 578);
        for (size_t i = 0; i < tone.size(); i += BL) {
            const float s = block(&tone[i], (int)std::min<size_t>(BL, tone.size() - i));
            (void)s;
            if (withPicture && i / BL == tone.size() / BL * 2 / 3) { waitFor(120); picture(f, target + L"\\2-recording.bmp"); }
        }
        click(f, 500, 578);
        if (withPicture) { waitFor(5); picture(f, target + L"\\3-detecting.bmp"); }
        waitFor(3000);
    };
    block(tone.data() + 48000, BL);
    check(memcmp(al.data(), el.data(), BL * 4) == 0, "Sound passes through unchanged");
    record(true);
    picture(f, target + L"\\4-notes.bmp");
    MemoryStream s1;
    const auto g = readState(k, &s1);
    const Score w = rateNotes(testCase.expected, g.notes);
    printf("       Notes: expected %d, detected %d, correct %d, tempo %.0f\n", w.expected, w.actual, w.hits, g.tempo);
    check(w.hits == w.expected && w.actual == w.expected, "All notes of the test recording are correct");
    check(g.tempo == 100 && !g.wasRunning, "Tempo taken from the music program");

    check(redirect(dll, "DoDragDrop", (void*)catchDrag), "Drag is intercepted for the test");
    SendMessageW(f, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(830, 580));
    SendMessageW(f, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(845, 575));
    int on90 = 0;
    for (size_t i = 0; i + 2 < dragged.size(); ++i) on90 += dragged[i] == 0x90 && dragged[i + 2] >= 45 && dragged[i + 1] >= 40 && dragged[i + 1] < 90;
    check(dragged.size() > 60 && !memcmp(dragged.data(), "MThd", 4) && on90 == (int)testCase.expected.size(), "Dragged MIDI file contains all notes");
    waitFor(40);
    click(f, 632, 578);
    float loudness = 0;
    for (int i = 0; i < 100; ++i) loudness = std::max(loudness, block(nullptr, 0));
    waitFor(60);
    picture(f, target + L"\\5-listen.bmp");
    check(loudness > 0.02f && loudness < 0.6f, "Listen plays sound at a healthy level");
    for (int i = 0; i < 1000; ++i) loudness = block(nullptr, 0);
    check(loudness == 0, "Listen ends by itself");

    context.state |= ProcessContext::kPlaying | ProcessContext::kProjectTimeMusicValid | ProcessContext::kBarPositionValid;
    context.projectTimeMusic = 9.5; context.barPositionMusic = 8;
    record(false);
    MemoryStream s2;
    const auto g2 = readState(k, &s2);
    check(g2.wasRunning && std::abs(g2.offset - 1.5) < 1e-9, "Position in the bar is kept when the song plays");

    // Set the key
    const auto dragOut = [&] {
        dragged.clear();
        SendMessageW(f, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(830, 580));
        SendMessageW(f, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(845, 575));
        std::vector<int> t;
        for (size_t i = 0; i + 2 < dragged.size(); ++i) if (dragged[i] == 0x90 && dragged[i + 2] >= 30 && dragged[i + 1] >= 40 && dragged[i + 1] < 90) t.push_back(dragged[i + 1]);
        return t;
    };
    click(f, 160, 530);
    waitFor(40);
    picture(f, target + L"\\7-key-panel.bmp");
    click(f, 104 + 74 + 9 * 51 + 20, 222 + 76 + 20);   // A Major
    waitFor(40);
    picture(f, target + L"\\8-key-a-major.bmp");
    MemoryStream s5;
    const auto g5 = readState(k, &s5);
    check(g5.key == 10 && g5.notes.size() == g2.notes.size() && g5.notes[0].noteNumber == g2.notes[0].noteNumber, "Key A Major set, hummed notes are kept");
    auto pitches = dragOut();
    bool fits = pitches.size() == g2.notes.size();
    for (size_t i = 0; i < pitches.size() && fits; ++i) fits = allowed(keyMask(10), pitches[i]) && std::abs(pitches[i] - g2.notes[i].noteNumber) <= 1;
    check(fits, "Dragged notes are all in A Major, moved by one semitone at most");
    click(f, 160, 530); click(f, 254, 256);             // Custom, takes over A Major
    click(f, 500, 300);                               // toggle a row
    waitFor(40);
    picture(f, target + L"\\9-custom.bmp");
    MemoryStream s6;
    const auto g6 = readState(k, &s6);
    check(g6.key == kKeyCustom && __builtin_popcount(g6.custom ^ keyMask(10)) == 1, "Custom key: a click in the rows toggles a note");
    click(f, 160 + 35, 610);                          // F on the small keyboard
    MemoryStream s6b;
    const auto g6b = readState(k, &s6b);
    check((g6b.custom ^ g6.custom) == 1u << 7, "Small keyboard toggles the clicked note");
    click(f, 160 + 35, 610);
    pitches = dragOut();
    fits = !pitches.empty();
    for (int t : pitches) fits = fits && allowed((uint16_t)g6.custom, t);
    check(fits, "Dragged notes follow the custom key");
    click(f, 160, 530); click(f, 160, 256);             // Off
    check(dragOut().size() == g2.notes.size(), "Key off again");

    // Find the key
    click(f, 160, 660);
    waitFor(40);
    picture(f, target + L"\\10-find-melody.bmp");
    click(f, 558, 350);
    for (size_t i = 0; i + BL < tone.size(); i += BL) block(&tone[i], BL);
    waitFor(60);
    picture(f, target + L"\\11-find-listening.bmp");
    click(f, 558, 350);
    waitFor(1500);
    picture(f, target + L"\\12-find-done.bmp");
    click(f, 472 + 40, 282);
    MemoryStream s7;
    const auto g7 = readState(k, &s7);
    printf("       Found from the song: %s\n", keyName(g7.key).c_str());
    // The test melody has only six different notes; it fits C and F Major
    fits = g7.key > 0;
    for (auto& n : testCase.expected) fits = fits && allowed(keyMask(g7.key), n.noteNumber);
    check(fits, "Key found from the song and set with one click");

    // Live
    sent.clear();
    click(f, 368, 578);
    const double liveFrom = samples;
    loudness = 0;
    for (size_t i = 0; i < tone.size(); i += BL) {
        loudness = std::max(loudness, block(&tone[i], (int)std::min<size_t>(BL, tone.size() - i)));
        if (i / BL == tone.size() / BL * 7 / 10) { waitFor(60); picture(f, target + L"\\13-live.bmp"); }
    }
    std::vector<Note> played;
    bool clean = true;
    int openNote = -1;
    for (auto& e : sent) {
        if (e.on) clean = clean && openNote < 0, openNote = e.tone, played.push_back({(e.position - liveFrom) / rate, 0, e.tone, 90});
        else clean = clean && openNote == e.tone, openNote = -1;
    }
    const Score wl = rateNotes(testCase.expected, played, 0, 0.15);
    printf("       Live: expected %d, sent %d, correct %d, delay %.0f ms\n", wl.expected, wl.actual, wl.hits, 1000 * wl.offset);
    check(wl.hits == wl.expected && wl.actual == wl.expected, "Live sends all notes");
    check(clean && openNote < 0, "Every live note is ended, never two at once");
    check(loudness == 0, "Microphone is muted in live mode");
    sent.clear();
    click(f, 800, 421);
    for (int i = 0; i < 160; ++i) block(nullptr, 0);
    check(sent.size() == 6 && sent[0].tone == 60 && sent[2].tone == 64 && sent[4].tone == 67 && sent[0].on && !sent[1].on, "Test notes arrive at the note output");
    // Stop in the middle of a note
    sent.clear();
    for (size_t i = (size_t)(0.5 * rate); i < (size_t)(0.9 * rate); i += BL) block(&tone[i], BL);
    click(f, 368, 578);
    block(nullptr, 0);
    check(sent.size() >= 2 && !sent.back().on, "No hanging note when Live ends in the middle of humming");
    waitFor(4000);
    MemoryStream s8;
    const auto g8 = readState(k, &s8);
    const Score w8 = rateNotes(testCase.expected, g8.notes);
    printf("       Recalculated after Live: expected %d, correct %d\n", w8.expected, w8.hits);
    check(w8.hits == w8.expected, "The exact notes are there after Live");
    // Longer than two minutes: the last two minutes are kept
    context.state &= ~ProcessContext::kPlaying;
    click(f, 368, 578);
    for (double t = 0; t < 119; t += BL / rate) block(nullptr, 0);
    for (size_t i = 0; i + BL < tone.size(); i += BL) block(&tone[i], BL);
    click(f, 368, 578);
    for (int i = 0; i < 300; ++i) { waitFor(100); MemoryStream sx; if (readState(k, &sx).notes.size() == testCase.expected.size() && readState(k, &sx).notes[0].start > 60) break; }
    MemoryStream s9;
    const auto g9 = readState(k, &s9);
    std::vector<Note> writeVar = g9.notes;
    const double shiftBy = writeVar.empty() ? 0 : writeVar[0].start - testCase.expected[0].start;
    for (auto& n : writeVar) n.start -= shiftBy;
    const Score w9 = rateNotes(testCase.expected, writeVar);
    check(w9.hits == w9.expected && shiftBy > 100 && shiftBy < 120, "Live longer than two minutes: the end is kept");
    // Music program without a note output, and an empty live recording
    withNotes = false;
    click(f, 368, 578);
    for (size_t i = 0; i < (size_t)rate; i += BL) block(nullptr, 0);
    waitFor(60);
    picture(f, target + L"\\14-live-no-output.bmp");
    click(f, 368, 578);
    waitFor(1500);
    MemoryStream s10;
    check(readState(k, &s10).notes.size() == g9.notes.size(), "Live without sound keeps the previous melody");
    withNotes = true;

    // Change the size
    ViewRect big(0, 0, 1500, 900);
    on->checkSizeConstraint(&big);
    check(big.getWidth() == 1250 && big.getHeight() == 900, "Window keeps its proportions when enlarged");
    on->onSize(&big);
    waitFor(60);
    picture(f, target + L"\\6-large.bmp");
    check(on->removed() == kResultTrue && !GetWindow(parentWindow, GW_CHILD), "Window closes cleanly");
    check(on->release() == 0, "Nothing of the window left in memory");

    // Save the project and open it again
    IComponent* k2 = nullptr;
    factory->createInstance(ci.cid, IComponent::iid, (void**)&k2);
    k2->initialize(&host);
    check(k2->setState(&s2) == kResultOk, "Saved project can be loaded");
    MemoryStream s3;
    check(readState(k2, &s3).notes.size() == g2.notes.size(), "Notes are back after loading");
    // A project from version 1.0 has no key at the end
    MemoryStream previous((void*)s5.getData(), s5.getSize() - 8);
    check(k2->setState(&previous) == kResultOk, "Project from version 1.0 can be loaded");
    MemoryStream s11;
    const auto g11 = readState(k2, &s11);
    check(g11.key == 0 && g11.notes.size() == g5.notes.size(), "Old notes are there, key is off");
    s5.seek(0, IBStream::kIBSeekSet, nullptr);
    MemoryStream s12;
    check(k2->setState(&s5) == kResultOk && readState(k2, &s12).key == 10, "Key is saved in the project");
    char garbage[64]; memset(garbage, 0x5a, 64);
    MemoryStream s4(garbage, 64);
    check(k2->setState(&s4) != kResultOk, "Broken data is rejected");
    k2->terminate(); k2->release();

    // Open the window several times, quit in the middle of the detection
    for (int i = 0; i < 5; ++i) {
        IPlugView* a2 = st->createView(ViewType::kEditor);
        a2->attached(parentWindow, kPlatformTypeHWND);
        waitFor(40);
        if (i == 4) {
            HWND h = GetWindow(parentWindow, GW_CHILD);
            click(h, 500, 578);
            for (size_t j = 0; j + BL < tone.size(); j += BL) block(&tone[j], BL);
            click(h, 500, 578);
        }
        a2->removed(); a2->release();
    }
    ap->setProcessing(false); k->setActive(false);
    check(k->terminate() == kResultOk, "Quitting in the middle of the detection works");
    st->release(); ap->release();
    check(k->release() == 0, "Nothing of the plugin left in memory");
    factory->release();
    if (off) off();
    DestroyWindow(parentWindow);
    printf("%s\n", failures ? "THERE ARE ERRORS" : "ALL GOOD");
    return failures ? 1 : 0;
}
