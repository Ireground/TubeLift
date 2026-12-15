#pragma once
#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "IregroundTheme.h"

// Skins + brightness / accent / tint, shared by all Ireground plugins
class TubeThemePanel : public juce::Component
{
public:
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    std::function<void()> onClose;

private:
    void hit (juce::Point<float> p, bool drag);
    int dragging = 0;   // 1 = brightness, 2 = tint strength
};

class TubeLiftEditor : public juce::AudioProcessorEditor,
                       private juce::Timer
{
public:
    explicit TubeLiftEditor (TubeLiftProcessor&);
    ~TubeLiftEditor() override = default;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    void timerCallback() override;

    enum Kind { None, DriveBox, Slider, SizeBtn, OsLive, OsRender, VoiceBtn, ThemeBtn };
    struct Target
    {
        Kind kind = None; int index = -1;
        bool operator== (const Target& o) const { return kind == o.kind && index == o.index; }
    };
    struct SliderDef
    {
        const char* id; const char* label; juce::Rectangle<float> row; float labelW, valueW; const juce::Colour* col; bool bipolar;
    };

    Target findTarget (juce::Point<float>) const;
    juce::RangedAudioParameter* param (const char* id) const { return proc.apvts.getParameter (id); }
    float value (const char* id) const { return proc.apvts.getRawParameterValue (id)->load(); }
    void setNorm (const char* id, float n);
    juce::String formatValue (int slider) const;
    juce::Rectangle<float> trackRect (const SliderDef&) const;
    void openSizeMenu();
    void openOsMenu (const char* id, juce::Rectangle<float> anchor);
    static float vuPos (float db);

    float uiScale() const { return (float) getWidth() / (float) W; }
    juce::Point<float> pos (const juce::MouseEvent& e) const { return e.position / uiScale(); }

    void drawPanel (juce::Graphics&, juce::Rectangle<float>, const juce::String& title, juce::Colour dot) const;
    void drawPill (juce::Graphics&, juce::Rectangle<float>, const juce::String& text, juce::Colour fill,
                   juce::Colour textCol, float fontSize = 11.0f) const;
    void drawMeter (juce::Graphics&) const;

    static constexpr int W = 640, H = 360;

    TubeLiftProcessor& proc;

    juce::Rectangle<float> pHeader, pDrive, pMeter, pFilters, pOut, driveBox, meterArea, levelBar, bSize, bOsLive, bOsRender, bVoice, bTheme;
    TubeThemePanel themePanel;
    int themePoll = 0;
    std::vector<SliderDef> sliders;

    float needleDb = -30.0f, levelDisp = 0.0f;

    Target hover, active;
    float dragStartX = 0, dragStartY = 0, dragStartVal = 0;
    bool dragFine = false;
    bool sizeReady = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TubeLiftEditor)
};
