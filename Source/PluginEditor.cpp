#include "PluginEditor.h"

namespace
{
    ith::Palette& T = ith::palette();
    const juce::Colour &cBgTop = T.bgTop, &cBgBot = T.bg, &cPanel = T.panel, &cEdge = T.line, &cInset = T.inset, &cInset2 = T.inset2,
                       &cLabel = T.label, &cText = T.text, &cTrack = T.track, &cBlue = T.accent;
    // colours that must stay apart in every skin (Cobalt's accent is amber)
    juce::Colour cOrange, cGreen, cPurple, cTeal;
    void syncColours()
    {
        cOrange = T.style == 1 ? T.accent : T.highlight;         // drive / hot
        cGreen  = T.style == 1 ? T.green  : T.accent;            // level bars
        cPurple = T.purple;
        cTeal   = T.style == 1 ? T.teal   : T.accent;
    }

    juce::Font mono (float size, bool bold = false)
    {
       #if JUCE_WINDOWS
        const juce::String name ("Consolas");
       #else
        const juce::String name (juce::Font::getDefaultMonospacedFontName());
       #endif
        return juce::Font (juce::FontOptions (name, size, bold ? juce::Font::bold : juce::Font::plain));
    }

    constexpr float vuMin = -20.0f, vuMax = 3.0f;
}

//==============================================================================
TubeLiftEditor::TubeLiftEditor (TubeLiftProcessor& p)
    : AudioProcessorEditor (p), proc (p)
{
    ith::ensureLoaded(); ith::poll(); syncColours();
    using R = juce::Rectangle<float>;
    pHeader  = R (10, 10, 620, 46);
    bVoice   = R (148, 23, 124, 20);
    bSize    = R (280, 23, 66, 20);
    bOsLive  = R (354, 23, 84, 20);
    bOsRender= R (446, 23, 98, 20);
    bTheme   = R (552, 23, 68, 20);

    pDrive   = R (10, 64, 300, 150);
    driveBox = R (24, 90, 272, 76);

    pMeter   = R (318, 64, 312, 150);
    meterArea = R (332, 90, 284, 112);

    pFilters = R (10, 222, 400, 128);
    pOut     = R (418, 222, 212, 128);
    levelBar = R (432, 330, 184, 8);

    sliders = {
        { "drive",   "DRIVE",    R (24, 176, 272, 26),  60, 52, &cOrange, false },
        { "lowcut",  "LOW CUT",  R (24, 248, 372, 26),  92, 84, &cTeal,   false },
        { "tone",    "TONE",     R (24, 276, 372, 26),  92, 84, &cTeal,   true  },
        { "highcut", "HIGH CUT", R (24, 304, 372, 26),  92, 84, &cTeal,   false },
        { "output",  "OUTPUT",   R (432, 248, 184, 26), 62, 70, &cPurple, false },
        { "mix",     "MIX",      R (432, 276, 184, 26), 62, 70, &cPurple, false },
    };

    // Read the saved size BEFORE setting resize limits: setResizeLimits() triggers resized()
    // at the minimum size, which used to overwrite the saved scale with 75%.
    const float s = juce::jlimit (0.75f, 2.5f, proc.uiScale.load());
    setResizable (true, true);
    setResizeLimits (W * 3 / 4, H * 3 / 4, W * 5 / 2, H * 5 / 2);
    if (auto* c = getConstrainer()) c->setFixedAspectRatio ((double) W / (double) H);
    setSize (juce::roundToInt (W * s), juce::roundToInt (H * s));
    sizeReady = true;
    addChildComponent (themePanel);
    themePanel.setBounds (286, 14, 344, 332);
    themePanel.onClose = [this] { themePanel.setVisible (false); repaint(); };
    resized();
    startTimerHz (30);
}

void TubeLiftEditor::resized() 
{
    if (sizeReady) proc.uiScale = uiScale();
    themePanel.setTransform (juce::AffineTransform::scale (uiScale()));
}

void TubeLiftEditor::timerCallback()
{
    if (++themePoll >= 30) { themePoll = 0; if (! themePanel.isVisible()) ith::poll(); }
    syncColours();

    // VU-ish ballistics for the ATTITUDE needle
    const float pk = proc.engine.attitudePeak.exchange (0.0f);
    const float db = pk > 1.0e-5f ? juce::Decibels::gainToDecibels (pk) : -60.0f;
    needleDb += (db > needleDb ? 0.45f : 0.12f) * (db - needleDb);

    const float lv = proc.outLevel.exchange (0.0f);
    const float ldb = lv > 1.0e-6f ? juce::Decibels::gainToDecibels (lv) : -120.0f;
    const float ln = juce::jlimit (0.0f, 1.0f, (ldb + 60.0f) / 60.0f);
    levelDisp = ln > levelDisp ? ln : levelDisp * 0.9f;
    repaint();
}

//==============================================================================
float TubeLiftEditor::vuPos (float db)
{
    // classic VU spacing: linear in voltage
    const float lo = juce::Decibels::decibelsToGain (vuMin), hi = juce::Decibels::decibelsToGain (vuMax);
    const float v = juce::Decibels::decibelsToGain (juce::jlimit (vuMin - 6.0f, vuMax + 1.0f, db));
    return juce::jlimit (-0.03f, 1.03f, (v - lo) / (hi - lo));
}

juce::Rectangle<float> TubeLiftEditor::trackRect (const SliderDef& s) const
{
    return { s.row.getX() + s.labelW, s.row.getY(), s.row.getWidth() - s.labelW - s.valueW, s.row.getHeight() };
}

juce::String TubeLiftEditor::formatValue (int i) const
{
    const juce::String id (sliders[(size_t) i].id);
    const float v = value (sliders[(size_t) i].id);
    if (id == "drive")   return juce::String (v, 1);
    if (id == "lowcut")  return v <= 20.5f ? juce::String ("OFF") : juce::String (juce::roundToInt (v)) + " Hz";
    if (id == "highcut") return v >= 19900.0f ? juce::String ("OFF") : juce::String (v / 1000.0f, 1) + " kHz";
    if (id == "tone")
    {
        const int t = juce::roundToInt (v * 100.0f);
        if (t == 0) return "FLAT";
        return (t < 0 ? "DARK " : "BRIGHT ") + juce::String (std::abs (t));
    }
    if (id == "output")  return (v > 0.04f ? "+" : "") + juce::String (v, 1) + " dB";
    return juce::String (juce::roundToInt (v)) + " %";
}

void TubeLiftEditor::setNorm (const char* id, float n)
{
    if (auto* p = param (id)) p->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, n));
}

TubeLiftEditor::Target TubeLiftEditor::findTarget (juce::Point<float> pt) const
{
    if (bVoice.contains (pt)) return { VoiceBtn, -1 };
    if (bTheme.contains (pt)) return { ThemeBtn, -1 };
    if (bSize.contains (pt)) return { SizeBtn, -1 };
    if (bOsLive.contains (pt)) return { OsLive, -1 };
    if (bOsRender.contains (pt)) return { OsRender, -1 };
    if (driveBox.contains (pt)) return { DriveBox, -1 };
    for (int i = 0; i < (int) sliders.size(); ++i)
        if (trackRect (sliders[(size_t) i]).expanded (6, 0).contains (pt)) return { Slider, i };
    return {};
}

//==============================================================================
void TubeLiftEditor::mouseMove (const juce::MouseEvent& e)
{
    const auto t = findTarget (pos (e));
    if (! (t == hover)) { hover = t; repaint(); }
}

void TubeLiftEditor::mouseExit (const juce::MouseEvent&) { hover = {}; repaint(); }

void TubeLiftEditor::mouseDown (const juce::MouseEvent& e)
{
    const auto t = findTarget (pos (e));
    active = {};
    dragStartX = pos (e).x;
    dragStartY = pos (e).y;
    dragFine = e.mods.isShiftDown();

    if (themePanel.isVisible()) { themePanel.setVisible (false); repaint(); if (t.kind == ThemeBtn) return; }
    if (t.kind == ThemeBtn) { themePanel.setVisible (true); themePanel.toFront (false); return; }
    if (t.kind == VoiceBtn)
    {
        // one click flips it, so the two sounds are easy to compare
        auto* p = param ("voice");
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->getValue() > 0.5f ? 0.0f : 1.0f);
        p->endChangeGesture();
        repaint();
        return;
    }
    if (t.kind == SizeBtn) { openSizeMenu(); return; }
    if (t.kind == OsLive)   { openOsMenu ("osLive",   bOsLive);   return; }
    if (t.kind == OsRender) { openOsMenu ("osRender", bOsRender); return; }
    if (t.kind == DriveBox || t.kind == Slider)
    {
        active = t;
        auto* p = param (t.kind == DriveBox ? "drive" : sliders[(size_t) t.index].id);
        dragStartVal = p->getValue();
        p->beginChangeGesture();
    }
    repaint();
}

void TubeLiftEditor::mouseDrag (const juce::MouseEvent& e)
{
    if (active.kind == None) return;
    const char* id = active.kind == DriveBox ? "drive" : sliders[(size_t) active.index].id;
    const bool fine = e.mods.isShiftDown();
    if (fine != dragFine)   // re-anchor so switching to fine mode doesn't jump
    {
        dragFine = fine;
        dragStartX = pos (e).x;
        dragStartY = pos (e).y;
        dragStartVal = param (id)->getValue();
    }
    const auto pt = pos (e);
    if (active.kind == Slider)
        setNorm (id, dragStartVal + (pt.x - dragStartX) / trackRect (sliders[(size_t) active.index]).getWidth() * (fine ? 0.15f : 1.0f));
    else
        setNorm (id, dragStartVal + (dragStartY - pt.y) / (fine ? 1200.0f : 180.0f));
    repaint();
}

void TubeLiftEditor::mouseUp (const juce::MouseEvent& e)
{
    if (active.kind == Slider)        param (sliders[(size_t) active.index].id)->endChangeGesture();
    else if (active.kind == DriveBox) param ("drive")->endChangeGesture();
    active = {};
    hover = findTarget (pos (e));
    repaint();
}

void TubeLiftEditor::mouseDoubleClick (const juce::MouseEvent& e)
{
    const auto t = findTarget (pos (e));
    if (t.kind != Slider && t.kind != DriveBox) return;
    auto* p = param (t.kind == DriveBox ? "drive" : sliders[(size_t) t.index].id);
    p->beginChangeGesture();
    p->setValueNotifyingHost (p->getDefaultValue());
    p->endChangeGesture();
    repaint();
}

void TubeLiftEditor::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (std::abs (w.deltaY) < 1.0e-4f) return;
    const float dir = w.deltaY > 0 ? 1.0f : -1.0f;
    const auto t = findTarget (pos (e));
    if (t.kind != Slider && t.kind != DriveBox) return;
    auto* p = param (t.kind == DriveBox ? "drive" : sliders[(size_t) t.index].id);
    p->beginChangeGesture();
    p->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, p->getValue() + dir * (e.mods.isShiftDown() ? 0.002f : 0.01f)));
    p->endChangeGesture();
    repaint();
}

void TubeLiftEditor::openSizeMenu()
{
    juce::PopupMenu m;
    const int pcts[] = { 100, 125, 150, 175, 200 };
    const int cur = juce::roundToInt (uiScale() * 100.0f);
    for (int i = 0; i < 5; ++i)
        m.addItem (i + 1, juce::String (pcts[i]) + "%", true, std::abs (cur - pcts[i]) <= 1);
    juce::Component::SafePointer<TubeLiftEditor> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this)
                                               .withTargetScreenArea (localAreaToGlobal ((bSize * uiScale()).toNearestInt())),
                     [safe, pcts] (int r)
                     {
                         if (safe == nullptr || r <= 0) return;
                         const float f = pcts[r - 1] / 100.0f;
                         safe->setSize (juce::roundToInt (W * f), juce::roundToInt (H * f));
                     });
}

void TubeLiftEditor::openOsMenu (const char* id, juce::Rectangle<float> anchor)
{
    juce::PopupMenu m;
    m.addSectionHeader (juce::String (id) == "osLive" ? "Oversampling while playing" : "Oversampling when rendering");
    const char* names[] = { "Off", "2x", "4x", "8x" };
    const int cur = juce::roundToInt (value (id));
    for (int i = 0; i < 4; ++i)
        m.addItem (i + 1, names[i], true, cur == i);
    juce::Component::SafePointer<TubeLiftEditor> safe (this);
    const juce::String pid (id);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this)
                                               .withTargetScreenArea (localAreaToGlobal ((anchor * uiScale()).toNearestInt())),
                     [safe, pid] (int r)
                     {
                         if (safe == nullptr || r <= 0) return;
                         if (auto* p = safe->proc.apvts.getParameter (pid))
                         {
                             p->beginChangeGesture();
                             p->setValueNotifyingHost (p->convertTo0to1 ((float) (r - 1)));
                             p->endChangeGesture();
                         }
                         safe->repaint();
                     });
}

//==============================================================================
void TubeLiftEditor::drawPanel (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& title, juce::Colour dot) const
{
    g.setColour (cPanel);
    g.fillRoundedRectangle (r, 7.0f);
    g.setColour (cEdge);
    g.drawRoundedRectangle (r.reduced (0.5f), 7.0f, 1.0f);
    g.setColour (cLabel);
    g.setFont (mono (12.0f));
    g.drawText (title, r.getX() + 14, r.getY() + 8, r.getWidth() - 40, 14, juce::Justification::centredLeft);
    g.setColour (dot);
    g.fillEllipse (r.getRight() - 19, r.getY() + 11, 8, 8);
}

void TubeLiftEditor::drawPill (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& text,
                               juce::Colour fill, juce::Colour textCol, float fontSize) const
{
    g.setColour (fill);
    g.fillRoundedRectangle (r, r.getHeight() / 2.0f);
    g.setColour (textCol);
    g.setFont (mono (fontSize, true));
    g.drawText (text, r, juce::Justification::centred);
}

void TubeLiftEditor::drawMeter (juce::Graphics& g) const
{
    g.setColour (cInset);
    g.fillRoundedRectangle (meterArea, 6.0f);

    const juce::Point<float> pivot (meterArea.getCentreX(), meterArea.getBottom() + 34.0f);
    const float radius = 118.0f;
    const float a0 = juce::degreesToRadians (-44.0f), a1 = juce::degreesToRadians (44.0f);
    auto angleFor = [&] (float db) { return a0 + (a1 - a0) * vuPos (db); };
    auto pointAt = [&] (float ang, float r) { return pivot.getPointOnCircumference (r, ang); };

    g.saveState();
    g.reduceClipRegion (meterArea.reduced (2).toNearestInt());

    // scale arc + hot zone
    {
        juce::Path arc;
        arc.addCentredArc (pivot.x, pivot.y, radius, radius, 0.0f, a0, angleFor (0.0f), true);
        g.setColour (cLabel);
        g.strokePath (arc, juce::PathStrokeType (1.5f));
        juce::Path hot;
        hot.addCentredArc (pivot.x, pivot.y, radius, radius, 0.0f, angleFor (0.0f), a1, true);
        g.setColour (cOrange);
        g.strokePath (hot, juce::PathStrokeType (4.0f));
    }

    // ticks + labels
    const float marks[] = { -20, -10, -7, -5, -3, -1, 0, 1, 2, 3 };
    g.setFont (mono (10.0f, true));
    for (float m : marks)
    {
        const float ang = angleFor (m);
        const bool big = m == -20 || m == -10 || m == -5 || m == 0 || m == 3 || m == -3 || m == -7;
        g.setColour (m > 0 ? cOrange : cText);
        g.drawLine ({ pointAt (ang, radius - (big ? 9.0f : 6.0f)), pointAt (ang, radius + 2.0f) }, 1.5f);
        if (big)
        {
            const auto lp = pointAt (ang, radius + 13.0f);
            const juce::String s = m > 0 ? "+" + juce::String ((int) m) : juce::String ((int) m);
            g.drawText (s, juce::Rectangle<float> (40, 12).withCentre (lp), juce::Justification::centred);
        }
    }

    // caption
    g.setFont (mono (11.0f, true));
    g.setColour (cLabel);
    g.drawText ("ATTITUDE", meterArea.getX(), meterArea.getBottom() - 30, meterArea.getWidth(), 14, juce::Justification::centred);

    // needle
    {
        const float ang = angleFor (needleDb);
        g.setColour (cText);
        g.drawLine ({ pointAt (ang, 30.0f), pointAt (ang, radius + 4.0f) }, 2.0f);
    }
    g.restoreState();

    // pivot cap
    g.setColour (cInset2);
    g.fillRoundedRectangle (meterArea.getX() + 110, meterArea.getBottom() - 12, meterArea.getWidth() - 220, 6, 3);
}

void TubeLiftEditor::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (cBgTop, 0, 0, cBgBot, 0, (float) getHeight(), false));
    g.fillAll();
    g.addTransform (juce::AffineTransform::scale (uiScale()));
    auto hov = [this] (Kind k, int idx = -1) { return hover.kind == k && hover.index == idx && active.kind == None; };

    const float drive = value ("drive");

    // ---------- header ----------
    g.setColour (cPanel);
    g.fillRoundedRectangle (pHeader, 7.0f);
    g.setColour (cEdge);
    g.drawRoundedRectangle (pHeader.reduced (0.5f), 7.0f, 1.0f);
    g.setFont (mono (25.0f, true));
    g.setColour (cText);
    g.drawText ("TUBE", pHeader.getX() + 16, pHeader.getY(), 90, pHeader.getHeight(), juce::Justification::centredLeft);
    g.setColour (cOrange);
    g.drawText ("LIFT", pHeader.getX() + 16 + 56, pHeader.getY(), 90, pHeader.getHeight(), juce::Justification::centredLeft);
    // sound: CLASSIC | FULL
    {
        g.setColour (cInset);
        g.fillRoundedRectangle (bVoice, 10.0f);
        const bool full = value ("voice") > 0.5f;
        auto left = bVoice.withWidth (70), right = bVoice.withTrimmedLeft (70);
        const auto on = full ? right : left;
        g.setColour (cOrange);
        g.fillRoundedRectangle (on, 10.0f);
        g.setColour (hov (VoiceBtn) ? cOrange : cEdge);
        g.drawRoundedRectangle (bVoice.reduced (0.5f), 10.0f, 1.0f);
        g.setFont (mono (11.0f, true));
        g.setColour (full ? cLabel : ith::onColour (cOrange));
        g.drawText ("CLASSIC", left, juce::Justification::centred);
        g.setColour (full ? ith::onColour (cOrange) : cLabel);
        g.drawText ("FULL", right, juce::Justification::centred);
    }
    drawPill (g, bTheme, "THEME", hov (ThemeBtn) ? cInset2 : cInset, cText);
    g.setColour (cEdge);
    g.drawRoundedRectangle (bTheme.reduced (0.5f), 10.0f, 1.0f);

    g.setColour (cEdge);
    g.drawRoundedRectangle (bSize.reduced (0.5f), bSize.getHeight() / 2.0f, 1.0f);
    drawPill (g, bSize.withTrimmedRight (0), juce::String (juce::roundToInt (uiScale() * 100.0f)) + "%  ", hov (SizeBtn) ? cInset2 : cInset, cText);
    {
        juce::Path tri;
        const float tx = bSize.getRight() - 12, ty = bSize.getCentreY();
        tri.addTriangle (tx - 3.5f, ty - 2, tx + 3.5f, ty - 2, tx, ty + 2.5f);
        g.setColour (cText);
        g.fillPath (tri);
    }
    // oversampling: live / render
    {
        const char* names[] = { "OFF", "2x", "4x", "8x" };
        auto pill = [&] (juce::Rectangle<float> r, const juce::String& label, const char* id, Kind k)
        {
            const bool h = hov (k);
            g.setColour (h ? cInset2 : cInset);
            g.fillRoundedRectangle (r, r.getHeight() / 2.0f);
            g.setColour (h ? cBlue.withAlpha (0.7f) : cEdge);
            g.drawRoundedRectangle (r.reduced (0.5f), r.getHeight() / 2.0f, 1.0f);
            g.setFont (mono (10.0f));
            g.setColour (cLabel);
            g.drawText (label, r.withTrimmedLeft (10), juce::Justification::centredLeft);
            g.setFont (mono (11.0f, true));
            g.setColour (cBlue);
            g.drawText (names[juce::jlimit (0, 3, juce::roundToInt (value (id)))], r.withTrimmedRight (20), juce::Justification::centredRight);
            juce::Path tri;
            const float tx = r.getRight() - 12, ty = r.getCentreY();
            tri.addTriangle (tx - 3.5f, ty - 2, tx + 3.5f, ty - 2, tx, ty + 2.5f);
            g.setColour (cText);
            g.fillPath (tri);
        };
        pill (bOsLive,   "LIVE",   "osLive",   OsLive);
        pill (bOsRender, "RENDER", "osRender", OsRender);
    }

    // ---------- drive ----------
    drawPanel (g, pDrive, "DRIVE", cOrange);
    g.setColour (cInset);
    g.fillRoundedRectangle (driveBox, 7.0f);
    if (hov (DriveBox) || active.kind == DriveBox)
    {
        g.setColour (cInset2);
        g.fillRoundedRectangle (driveBox.reduced (4), 5.0f);
    }
    {
        // 0-10 step bars along the bottom of the box
        const auto bars = juce::Rectangle<float> (driveBox.getX() + 12, driveBox.getBottom() - 16, driveBox.getWidth() - 24, 8);
        const float bw = bars.getWidth() / 20.0f;
        const int lit = juce::roundToInt (drive * 2.0f);
        for (int k = 0; k < 20; ++k)
        {
            g.setColour (k < lit ? (k >= 16 ? cOrange : cGreen) : cTrack.withAlpha (0.45f));
            g.fillRoundedRectangle (bars.getX() + k * bw + 1.0f, bars.getY(), bw - 2.0f, bars.getHeight(), 1.5f);
        }
        g.setColour (cLabel);
        g.setFont (mono (10.0f));
        g.drawText ("DRAG / WHEEL", driveBox.getX() + 12, driveBox.getY() + 7, 120, 12, juce::Justification::centredLeft);
        g.drawText ("DBL-CLICK = 3.0", driveBox.getRight() - 132, driveBox.getY() + 7, 120, 12, juce::Justification::centredRight);
        g.setColour (cOrange);
        g.setFont (mono (36.0f, true));
        g.drawText (juce::String (drive, 1), driveBox.withTrimmedTop (8).withTrimmedBottom (20), juce::Justification::centred);
    }

    // ---------- meter ----------
    drawPanel (g, pMeter, "ATTITUDE", cBlue);
    drawMeter (g);

    // ---------- filters / output ----------
    drawPanel (g, pFilters, "FILTERS & TONE", cTeal);
    drawPanel (g, pOut, "OUTPUT", cPurple);
    for (int i = 0; i < (int) sliders.size(); ++i)
    {
        const auto& s = sliders[(size_t) i];
        const auto tr = trackRect (s);
        const bool hot = hov (Slider, i) || (active.kind == Slider && active.index == i);
        g.setFont (mono (11.0f));
        g.setColour (cLabel);
        g.drawText (s.label, s.row.getX(), s.row.getY(), s.labelW - 6, s.row.getHeight(), juce::Justification::centredLeft);
        g.setFont (mono (12.0f, true));
        g.setColour (cText);
        g.drawText (formatValue (i), tr.getRight() + 4, s.row.getY(), s.valueW - 4, s.row.getHeight(), juce::Justification::centredRight);

        const float n = param (s.id)->getValue();
        const float y = tr.getCentreY();
        g.setColour (cTrack);
        g.fillRect (tr.getX(), y - 1, tr.getWidth(), 2.0f);
        g.setColour (*s.col);
        if (s.bipolar)
        {
            const float cx = tr.getX() + 0.5f * tr.getWidth(), hx = tr.getX() + n * tr.getWidth();
            g.fillRect (std::min (cx, hx), y - 1, std::abs (hx - cx), 2.0f);
        }
        else
            g.fillRect (tr.getX(), y - 1, n * tr.getWidth(), 2.0f);
        g.setColour (hot ? cText : *s.col);
        g.fillEllipse (tr.getX() + n * tr.getWidth() - 6.0f, y - 6.0f, 12.0f, 12.0f);   // round handle, easy to grab
        g.setColour (cPanel);
        g.fillEllipse (tr.getX() + n * tr.getWidth() - 2.0f, y - 2.0f, 4.0f, 4.0f);
    }

    g.setColour (cInset);
    g.fillRoundedRectangle (levelBar, 4.0f);
    g.setColour (levelDisp > 0.95f ? cOrange : cGreen);
    g.fillRoundedRectangle (levelBar.withWidth (std::max (8.0f, levelDisp * levelBar.getWidth())), 4.0f);
    g.setFont (mono (10.0f));
    g.setColour (cLabel);
    g.drawText ("LEVEL", levelBar.getX(), levelBar.getY() - 16, 80, 12, juce::Justification::centredLeft);
}


//==============================================================================
// Theme panel
namespace
{
    constexpr float tpW = 344, tpH = 332;
    juce::Rectangle<float> skinPill (int i) { const float pw = (tpW - 32 - 12) / 3.0f; return { 16 + i * (pw + 6), 36, pw, 26 }; }
    constexpr float brY = 100, tsY = 254, slX = 22, slW = tpW - 44;
    juce::Point<float> accentDot (int i) { return { 28.0f + i * 34.0f, 148.0f }; }
    juce::Point<float> tintDot (int i)   { return { 26.0f + i * 32.0f, 202.0f }; }
    const juce::Rectangle<float> resetR (16, tpH - 42, 100, 26), doneR (tpW - 116, tpH - 42, 100, 26);

    void pillDraw (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& t, bool on)
    {
        g.setColour (on ? T.accent : T.inset2);
        g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
        g.setColour (on ? ith::onColour (T.accent) : T.text);
        g.setFont (mono (11.5f, true));
        g.drawText (t, r, juce::Justification::centred);
    }

    void sliderDraw (juce::Graphics& g, float y, float v)
    {
        g.setColour (T.track);
        g.fillRoundedRectangle (slX, y - 2, slW, 4, 2);
        g.setColour (T.accent);
        g.fillRoundedRectangle (slX, y - 2, std::max (4.0f, v * slW), 4, 2);
        const float hx = slX + v * slW;
        g.fillEllipse (hx - 7, y - 7, 14, 14);
        g.setColour (T.text);
        g.drawEllipse (hx - 6.25f, y - 6.25f, 12.5f, 12.5f, 1.5f);
    }
}

void TubeThemePanel::paint (juce::Graphics& g)
{
    auto& st = ith::state();
    auto& a = st.cur();
    auto r = getLocalBounds().toFloat();
    g.setColour (juce::Colours::black.withAlpha (0.4f));
    g.fillRoundedRectangle (r.reduced (2).translated (2, 4), 10);
    g.setColour (T.panel);
    g.fillRoundedRectangle (r.reduced (2), 10);
    g.setColour (T.line);
    g.drawRoundedRectangle (r.reduced (2.5f), 10, 1.0f);
    g.setFont (mono (14.0f, true)); g.setColour (T.title);
    g.drawText ("THEME", juce::Rectangle<float> (16, 10, 200, 18), juce::Justification::centredLeft);

    auto label = [&] (float y, const juce::String& l, const juce::String& rt)
    {
        g.setFont (mono (11.0f, true)); g.setColour (T.label);
        g.drawText (l, juce::Rectangle<float> (16, y, tpW - 32, 14), juce::Justification::centredLeft);
        g.setFont (mono (11.0f));
        g.drawText (rt, juce::Rectangle<float> (16, y, tpW - 32, 14), juce::Justification::centredRight);
    };

    for (int i = 0; i < ith::numSkins; ++i) pillDraw (g, skinPill (i), juce::String (ith::skins[i].name).toUpperCase(), st.skin == i);

    label (74, "BRIGHTNESS", "light <-> dark");
    sliderDraw (g, brY, a.bright);

    label (118, "ACCENT COLOUR", "last dot = any colour");
    for (int i = 0; i <= ith::numAccents; ++i)
    {
        const auto c = accentDot (i); const float rr = 11;
        const bool custom = i == ith::numAccents;
        bool sel = custom;
        if (custom) { for (int k = 0; k < ith::numAccents; ++k) if (a.accent == juce::Colour (ith::accents[k])) sel = false; }
        else sel = a.accent == juce::Colour (ith::accents[i]);
        if (custom)
        {
            juce::ColourGradient rainbow (juce::Colours::red, c.x - rr, c.y, juce::Colours::blue, c.x + rr, c.y, false);
            rainbow.addColour (0.33, juce::Colours::yellow); rainbow.addColour (0.66, juce::Colours::lime);
            g.setGradientFill (rainbow);
            g.fillEllipse (c.x - rr, c.y - rr, 2 * rr, 2 * rr);
            g.setColour (a.accent);
            g.fillEllipse (c.x - rr * 0.55f, c.y - rr * 0.55f, rr * 1.1f, rr * 1.1f);
        }
        else
        {
            g.setColour (juce::Colour (ith::accents[i]));
            g.fillEllipse (c.x - rr, c.y - rr, 2 * rr, 2 * rr);
        }
        if (sel) { g.setColour (T.text); g.drawEllipse (c.x - rr - 3, c.y - rr - 3, 2 * rr + 6, 2 * rr + 6, 2.0f); }
    }

    label (172, "BACKGROUND TINT", "");
    for (int i = 0; i < ith::numTints; ++i)
    {
        const auto c = tintDot (i); const float rr = 11;
        const auto& t = ith::tints[i];
        g.setColour (ith::hsl (t.hue, std::min (100.0f, t.sat * 1.8f), t.sat > 60 ? 48.0f : 62.0f));
        g.fillEllipse (c.x - rr, c.y - rr, 2 * rr, 2 * rr);
        if (a.tint == i) { g.setColour (T.text); g.drawEllipse (c.x - rr - 3, c.y - rr - 3, 2 * rr + 6, 2 * rr + 6, 2.0f); }
    }

    label (228, "TINT STRENGTH", juce::String (juce::roundToInt (a.tintStrength * 100)) + "%");
    sliderDraw (g, tsY, a.tintStrength);

    pillDraw (g, resetR, "RESET", false);
    pillDraw (g, doneR, "DONE", true);
}

void TubeThemePanel::hit (juce::Point<float> p, bool drag)
{
    auto& st = ith::state();
    auto& a = st.cur();
    auto changed = [&] { ith::rebuild(); syncColours(); ith::save(); if (auto* top = getTopLevelComponent()) top->repaint(); };

    if (drag)
    {
        const float v = juce::jlimit (0.0f, 1.0f, (p.x - slX) / slW);
        if (dragging == 1) a.bright = v;
        if (dragging == 2) a.tintStrength = v;
        ith::rebuild(); syncColours();
        if (auto* top = getTopLevelComponent()) top->repaint();
        return;
    }

    for (int i = 0; i < ith::numSkins; ++i) if (skinPill (i).contains (p)) { st.skin = i; changed(); return; }
    if (std::abs (p.y - brY) < 10 && p.x > slX - 8 && p.x < slX + slW + 8) { dragging = 1; hit (p, true); return; }
    if (std::abs (p.y - tsY) < 10 && p.x > slX - 8 && p.x < slX + slW + 8) { dragging = 2; hit (p, true); return; }
    for (int i = 0; i <= ith::numAccents; ++i)
    {
        if (accentDot (i).getDistanceFrom (p) > 12) continue;
        if (i < ith::numAccents) { a.accent = juce::Colour (ith::accents[i]); changed(); return; }

        struct Picker : public juce::ColourSelector, private juce::ChangeListener
        {
            std::function<void (juce::Colour)> onPick;
            Picker() : juce::ColourSelector (juce::ColourSelector::showColourspace | juce::ColourSelector::showSliders)
            { setSize (300, 280); addChangeListener (this); }
            void changeListenerCallback (juce::ChangeBroadcaster*) override { if (onPick) onPick (getCurrentColour()); }
        };
        auto pk = std::make_unique<Picker>();
        pk->setCurrentColour (a.accent, juce::dontSendNotification);
        pk->setColour (juce::ColourSelector::backgroundColourId, T.panel);
        juce::Component::SafePointer<TubeThemePanel> safe (this);
        pk->onPick = [safe] (juce::Colour c)
        {
            if (safe == nullptr) return;
            ith::state().cur().accent = c.withAlpha (1.0f);
            ith::rebuild(); syncColours(); ith::save();
            if (auto* top = safe->getTopLevelComponent()) top->repaint();
        };
        const auto dot = accentDot (i);
        juce::CallOutBox::launchAsynchronously (std::move (pk), localAreaToGlobal (juce::Rectangle<float> (dot.x - 11, dot.y - 11, 22, 22)).toNearestInt(), nullptr);
        return;
    }
    for (int i = 0; i < ith::numTints; ++i) if (tintDot (i).getDistanceFrom (p) <= 12) { a.tint = i; changed(); return; }
    if (resetR.contains (p)) { a = ith::State::defaults (st.skin); changed(); return; }
    if (doneR.contains (p)) { if (onClose) onClose(); return; }
}

void TubeThemePanel::mouseDown (const juce::MouseEvent& e) { dragging = 0; hit (e.position, false); }
void TubeThemePanel::mouseDrag (const juce::MouseEvent& e) { if (dragging != 0) hit (e.position, true); }
void TubeThemePanel::mouseUp (const juce::MouseEvent&) { if (dragging != 0) { dragging = 0; ith::save(); } }

