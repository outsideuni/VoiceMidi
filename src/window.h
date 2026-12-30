#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <functional>
#include <string>
#include <vector>
#include "pluginterfaces/gui/iplugviewcontentscalesupport.h"
#include "public.sdk/source/common/pluginview.h"
#include "plugin.h"

class PluginWindow : public Steinberg::CPluginView, public Steinberg::IPlugViewContentScaleSupport {
public:
    explicit PluginWindow(MelodyPlugin* p);
    ~PluginWindow() override;

    Steinberg::tresult PLUGIN_API isPlatformTypeSupported(Steinberg::FIDString t) override;
    Steinberg::tresult PLUGIN_API attached(void* parentWindow, Steinberg::FIDString t) override;
    Steinberg::tresult PLUGIN_API removed() override;
    Steinberg::tresult PLUGIN_API onSize(Steinberg::ViewRect* r) override;
    Steinberg::tresult PLUGIN_API canResize() override { return Steinberg::kResultTrue; }
    Steinberg::tresult PLUGIN_API checkSizeConstraint(Steinberg::ViewRect* r) override;
    Steinberg::tresult PLUGIN_API setContentScaleFactor(ScaleFactor f) override;

    OBJ_METHODS(PluginWindow, CPluginView)
    DEFINE_INTERFACES
        DEF_INTERFACE(Steinberg::IPlugViewContentScaleSupport)
    END_DEFINE_INTERFACES(CPluginView)
    REFCOUNT_METHODS(CPluginView)

private:
    // Everything clickable: fixed buttons, then keys (KeyFirst + key) and notes (NoteFirst + MIDI number)
    enum Button { Nothing = -1, Record, Live, Listen, DragNotes, Save, Count, KeyField = 10, FindKey, HearSong, TestNotes,
                 PanelBackground, KeyFirst = 100, NoteFirst = 200 };
    enum class Panel { Closed, Keys, Finder };
    struct Surface { D2D1_RECT_F r; int id; };
    static LRESULT CALLBACK windowProc(HWND h, UINT m, WPARAM w, LPARAM l);
    LRESULT messageText(UINT m, WPARAM w, LPARAM l);
    void drawAll(ID2D1RenderTarget* z, float wide, float pitchHeight);
    void stage(ID2D1RenderTarget* z);
    void notesPicture(ID2D1RenderTarget* z);
    void livePicture(ID2D1RenderTarget* z);
    void grid(ID2D1RenderTarget* z, int low, int high, float pitchHeight);
    void headerLine(ID2D1RenderTarget* z);
    void levelMeter(ID2D1RenderTarget* z);
    void housing(ID2D1RenderTarget* z);
    void keyField(ID2D1RenderTarget* z);
    void desk(ID2D1RenderTarget* z);
    void noteField(ID2D1RenderTarget* z);
    void panelBackground(ID2D1RenderTarget* z, D2D1_RECT_F r);
    void note(ID2D1RenderTarget* z, float a, float upper, float b, float lower, bool isSounding);
    // Tools for metal, light and glowing lines
    void gradient(ID2D1RenderTarget* z, D2D1_RECT_F r, float roundButton, D2D1_COLOR_F upper, D2D1_COLOR_F lower);
    void ball(ID2D1RenderTarget* z, float x, float y, float r, D2D1_COLOR_F bright, D2D1_COLOR_F dark);
    void glow(ID2D1RenderTarget* z, float x, float y, float r, D2D1_COLOR_F c);
    void grain(ID2D1RenderTarget* z, D2D1_RECT_F r);
    void screw(ID2D1RenderTarget* z, float x, float y);
    void arc(ID2D1RenderTarget* z, float x, float y, float r, float fromWhere, float until, float thickness, D2D1_COLOR_F c);
    void polyline(ID2D1RenderTarget* z, float thickness, D2D1_COLOR_F c, const std::function<void(ID2D1GeometrySink*)>& drawPath);
    void wordmark(ID2D1RenderTarget* z, float x, float y, float g);
    void keyPanel(ID2D1RenderTarget* z);
    void finderPanel(ID2D1RenderTarget* z);
    void switchButton(ID2D1RenderTarget* z, D2D1_RECT_F r, const std::wstring& s, int id, bool chosen, const wchar_t* lower = nullptr);
    void toneRange(int& low, int& high) const;
    std::vector<Surface> areas() const;
    void clocks();
    bool isActive(int k) const;
    int hits(LPARAM l) const;
    void press(int k);
    void startDrag();
    void save();
    void showMessage(const wchar_t* t, bool warning = false);
    std::wstring statusLine(bool& warning) const;
    void text(ID2D1RenderTarget* z, const std::wstring& s, IDWriteTextFormat* f, D2D1_RECT_F r, D2D1_COLOR_F c);

    MelodyPlugin* plugin_;
    HWND window_ = nullptr;
    ID2D1Factory* d2d_ = nullptr;
    IDWriteFactory* fonts_ = nullptr;
    ID2D1HwndRenderTarget* surface_ = nullptr;
    IDWriteTextFormat *fTitle_ = nullptr, *fText_ = nullptr, *fRight_ = nullptr, *fButton_ = nullptr,
                      *fTiny_ = nullptr, *fCenter_ = nullptr, *fBig_ = nullptr, *fNote_ = nullptr, *fLine_ = nullptr, *fChoice_ = nullptr, *fParagraph_ = nullptr;
    int hover_ = Nothing, pressed_ = Nothing;
    Panel panel_ = Panel::Closed;
    POINT pressPoint_{};
    bool ole_ = false;
    float level_ = 0, shown_ = -1, hold_ = 0;
    ULONGLONG holdUntil_ = 0;
    int liveLow_ = 58, liveHigh_ = 75;
    int snapshot_ = -1;
    std::wstring message_;
    bool messageWarns_ = false;
    ULONGLONG messageUntil_ = 0, lastSound_ = 0, lastBlock_ = 0;
    unsigned blocks_ = 0;
    std::vector<float> envelope_;
};
