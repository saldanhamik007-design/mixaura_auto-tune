#include "DistrhoUI.hpp"
#include "DistrhoPluginInfo.h"

#include "PresetBank.hpp"
#include "dsp/PitchCorrector.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

START_NAMESPACE_DISTRHO

class MixXaurAutoTuneUI final : public UI
{
public:
    MixXaurAutoTuneUI()
        : UI(DISTRHO_UI_DEFAULT_WIDTH, DISTRHO_UI_DEFAULT_HEIGHT)
    {
        initializeDefaults();
        setGeometryConstraints(1152, 720, true, false);
        loadSharedResources();
    }

protected:
    void parameterChanged(uint32_t index, float value) override
    {
        if (index >= parameters_.size())
            return;
        parameters_[index] = value;
        if (index == kParameterPreset) {
            const int preset = static_cast<int>(std::lround(value));
            if (preset < mixaura::customPresetIndex)
                selectedCategory_ = std::clamp(preset / 4, 0, 3);
            else if (preset >= mixaura::firstUserPresetIndex)
                showUserPresets_ = true;
        }
        if (index == kParameterTargetFrequencyMeter)
            appendPitchHistory();
        repaint();
    }

    void stateChanged(const char* key, const char* value) override
    {
        const int slot = userPresetSlot(key);
        if (slot < 0)
            return;
        parseUserPreset(static_cast<std::size_t>(slot), value);
        repaint();
    }

    void onNanoDisplay() override
    {
        const float sx = static_cast<float>(getWidth()) / designWidth;
        const float sy = static_cast<float>(getHeight()) / designHeight;
        save();
        scale(sx, sy);

        drawBackground();
        drawHeader();
        drawAutoKeyAndVoice();
        drawPitchMonitor();
        drawPresetControls();
        drawScaleMap();
        drawAdvancedControls();
        drawFooter();

        restore();
    }

    bool onMouse(const MouseEvent& event) override
    {
        const float x = static_cast<float>(event.pos.getX()) * designWidth / getWidth();
        const float y = static_cast<float>(event.pos.getY()) * designHeight / getHeight();

        if (!event.press) {
            if (draggingParameter_ >= 0) {
                editParameter(static_cast<uint32_t>(draggingParameter_), false);
                draggingParameter_ = -1;
                repaint();
                return true;
            }
            return false;
        }
        if (event.button != 1)
            return false;

        if (handleModeClick(x, y) || handleHeaderClick(x, y) ||
            handleAutoKeyClick(x, y) || handlePresetClick(x, y) ||
            handleScaleClick(x, y) || handleAdvancedClick(x, y))
            return true;
        return false;
    }

    bool onMotion(const MotionEvent& event) override
    {
        if (draggingParameter_ < 0)
            return false;
        const float x = static_cast<float>(event.pos.getX()) * designWidth / getWidth();
        dragTo(x);
        return true;
    }

private:
    struct PitchPoint {
        float detectedMidi = 0.0f;
        float targetMidi = 0.0f;
        float confidence = 0.0f;
    };

    static constexpr float designWidth = 1440.0f;
    static constexpr float designHeight = 900.0f;
    static constexpr std::size_t pitchHistorySize = 280;
    static constexpr std::array<const char*, 12> noteNames{{
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    }};
    static constexpr std::array<const char*, 3> scaleNames{{
        "Chromatic", "Major", "Minor"
    }};
    static constexpr std::array<const char*, 3> modeNames{{
        "NATURAL", "MODERN", "HARD TUNE"
    }};
    static constexpr std::array<const char*, 4> voiceRangeNames{{
        "Auto", "Low", "Mid", "High"
    }};
    static constexpr std::array<const char*, 4> categoryNames{{
        "NATURAL", "MODERN", "AGGRESSIVE", "VOICE"
    }};
    static constexpr std::array<std::array<float, 12>, 4> userPresetDefaults{{
        {{78.0f, 68.0f, 0.0f, 0.0f, 0.0f, 62.0f, 78.0f, 0.0f,
          10.0f, 1.0f, 440.0f, 0.0f}},
        {{78.0f, 68.0f, 0.0f, 0.0f, 0.0f, 62.0f, 78.0f, 0.0f,
          10.0f, 1.0f, 440.0f, 0.0f}},
        {{78.0f, 68.0f, 0.0f, 0.0f, 0.0f, 62.0f, 78.0f, 0.0f,
          10.0f, 1.0f, 440.0f, 0.0f}},
        {{78.0f, 68.0f, 0.0f, 0.0f, 0.0f, 62.0f, 78.0f, 0.0f,
          10.0f, 1.0f, 440.0f, 0.0f}}
    }};
    static constexpr std::array<const char*, kStateCount> userPresetStateKeys{{
        "user_preset_1", "user_preset_2", "user_preset_3", "user_preset_4"
    }};

    void initializeDefaults()
    {
        const auto& preset = mixaura::factoryPresets[0];
        parameters_[kParameterCorrection] = preset.correction * 100.0f;
        parameters_[kParameterRetune] = preset.retuneMilliseconds;
        parameters_[kParameterKey] = 0.0f;
        parameters_[kParameterScale] = 0.0f;
        parameters_[kParameterBypass] = 0.0f;
        parameters_[kParameterHumanize] = preset.humanize * 100.0f;
        parameters_[kParameterVibratoPreserve] = preset.vibratoPreserve * 100.0f;
        parameters_[kParameterCorrectionMode] = static_cast<float>(preset.mode);
        parameters_[kParameterFlexTune] = preset.flexTuneCents;
        parameters_[kParameterFormantPreserve] = preset.formantPreserve ? 1.0f : 0.0f;
        parameters_[kParameterReferenceTuning] = 440.0f;
        parameters_[kParameterVoiceRange] = static_cast<float>(preset.voiceRange);
        parameters_[kParameterPreset] = 0.0f;
    }

    static bool inside(const float x, const float y, const float left, const float top,
                       const float width, const float height) noexcept
    {
        return x >= left && x <= left + width && y >= top && y <= top + height;
    }

    void drawText(const float x, const float y, const float size, const char* value,
                  const int red, const int green, const int blue,
                  const int alignment = ALIGN_LEFT | ALIGN_TOP)
    {
        fontFace("sans");
        fontSize(size);
        textAlign(alignment);
        fillColor(red, green, blue);
        text(x, y, value, nullptr);
    }

    void drawPanel(const float x, const float y, const float width, const float height)
    {
        beginPath();
        roundedRect(x, y, width, height, 15.0f);
        fillColor(17, 28, 42);
        fill();
        strokeColor(43, 60, 81);
        strokeWidth(1.2f);
        stroke();
    }

    void drawButton(const float x, const float y, const float width, const float height,
                    const char* label, const bool selected, const bool accent = false)
    {
        beginPath();
        roundedRect(x, y, width, height, 8.0f);
        if (selected)
            fillColor(accent ? 23 : 23, accent ? 64 : 48, accent ? 61 : 59);
        else
            fillColor(20, 33, 50);
        fill();
        strokeColor(selected ? (accent ? 78 : 57) : 52,
                    selected ? (accent ? 216 : 126) : 71,
                    selected ? (accent ? 200 : 120) : 92);
        strokeWidth(1.0f);
        stroke();
        drawText(x + width * 0.5f, y + height * 0.5f, 9.0f, label,
                 selected ? 96 : 145, selected ? 225 : 168, selected ? 211 : 191,
                 ALIGN_CENTER | ALIGN_MIDDLE);
    }

    void drawRule(const float x1, const float y, const float x2)
    {
        beginPath();
        moveTo(x1, y);
        lineTo(x2, y);
        strokeColor(41, 58, 78);
        strokeWidth(1.0f);
        stroke();
    }

    void drawVerticalRule(const float x, const float y1, const float y2)
    {
        beginPath();
        moveTo(x, y1);
        lineTo(x, y2);
        strokeColor(41, 58, 78);
        strokeWidth(1.0f);
        stroke();
    }

    void drawBackground()
    {
        beginPath();
        rect(0.0f, 0.0f, designWidth, designHeight);
        fillColor(6, 11, 19);
        fill();
        beginPath();
        roundedRect(28.0f, 24.0f, 1384.0f, 852.0f, 22.0f);
        fillColor(9, 17, 28);
        fill();
        strokeColor(43, 60, 80);
        strokeWidth(1.5f);
        stroke();
        beginPath();
        roundedRect(28.0f, 24.0f, 1384.0f, 111.0f, 22.0f);
        fillColor(23, 38, 56);
        fill();
        beginPath();
        rect(28.0f, 112.0f, 1384.0f, 23.0f);
        fillColor(23, 38, 56);
        fill();
        drawRule(28.0f, 135.0f, 1412.0f);
    }

    void drawHeader()
    {
        beginPath();
        moveTo(57.0f, 65.0f);
        lineTo(75.0f, 52.0f);
        lineTo(93.0f, 65.0f);
        lineTo(93.0f, 89.0f);
        lineTo(75.0f, 102.0f);
        lineTo(57.0f, 89.0f);
        closePath();
        fillColor(20, 43, 57);
        fill();
        strokeColor(84, 221, 206);
        strokeWidth(1.6f);
        stroke();
        beginPath();
        moveTo(64.0f, 77.0f);
        lineTo(70.0f, 77.0f);
        lineTo(74.0f, 66.0f);
        lineTo(79.0f, 89.0f);
        lineTo(84.0f, 73.0f);
        lineTo(88.0f, 77.0f);
        lineTo(91.0f, 77.0f);
        strokeColor(99, 230, 213);
        strokeWidth(2.2f);
        stroke();
        drawText(106.0f, 55.0f, 20.0f, "MIXAURA", 241, 245, 249);
        drawText(106.0f, 80.0f, 10.0f, "AUTO-TUNE", 145, 165, 187);

        beginPath();
        roundedRect(344.0f, 48.0f, 206.0f, 55.0f, 12.0f);
        fillColor(20, 33, 50);
        fill();
        strokeColor(64, 83, 106);
        strokeWidth(1.0f);
        stroke();
        drawText(360.0f, 60.0f, 8.0f, "PRESET", 101, 125, 150);
        const int preset = std::clamp(
            static_cast<int>(std::lround(parameters_[kParameterPreset])), 0,
            mixaura::presetParameterMaximum);
        char presetTitle[48]{};
        const char* presetName = preset < static_cast<int>(mixaura::factoryPresets.size())
                                     ? mixaura::factoryPresets[static_cast<std::size_t>(preset)].name
                                     : preset == mixaura::customPresetIndex
                                           ? "Custom Settings"
                                           : userPresetName(preset -
                                                            mixaura::firstUserPresetIndex);
        std::snprintf(presetTitle, sizeof(presetTitle), "%s", presetName);
        drawText(360.0f, 79.0f, 13.0f, presetTitle, 241, 245, 249);
        beginPath();
        moveTo(521.0f, 70.0f);
        lineTo(527.0f, 76.0f);
        lineTo(533.0f, 70.0f);
        strokeColor(141, 162, 184);
        strokeWidth(1.6f);
        stroke();

        drawText(574.0f, 48.0f, 8.0f, "CORRECTION MODE", 101, 125, 150);
        const int mode = std::clamp(
            static_cast<int>(std::lround(parameters_[kParameterCorrectionMode])), 0, 2);
        for (int i = 0; i < 3; ++i)
            drawButton(574.0f + i * 105.0f, 65.0f, 100.0f, 38.0f, modeNames[i],
                       i == mode, true);
        drawText(624.0f, 109.0f, 7.0f, "gentle · timbre-first", 102, 124, 145,
                 ALIGN_CENTER | ALIGN_TOP);
        drawText(729.0f, 109.0f, 7.0f, "firm · smooth transitions", 102, 124, 145,
                 ALIGN_CENTER | ALIGN_TOP);
        drawText(834.0f, 109.0f, 7.0f, "fast · deliberate effect", 102, 124, 145,
                 ALIGN_CENTER | ALIGN_TOP);

        beginPath();
        roundedRect(1095.0f, 52.0f, 126.0f, 46.0f, 12.0f);
        fillColor(48, 39, 26);
        fill();
        strokeColor(140, 105, 53);
        stroke();
        drawText(1158.0f, 62.0f, 9.0f, "CONCEPT V3", 243, 199, 121,
                 ALIGN_CENTER | ALIGN_TOP);
        drawText(1158.0f, 78.0f, 9.0f, "illustrative shell", 217, 182, 119,
                 ALIGN_CENTER | ALIGN_TOP);

        const bool bypass = parameters_[kParameterBypass] >= 0.5f;
        beginPath();
        roundedRect(1233.0f, 52.0f, 117.0f, 46.0f, 12.0f);
        fillColor(bypass ? 53 : 36, 33, 42);
        fill();
        strokeColor(bypass ? 117 : 94, 65, 75);
        stroke();
        beginPath();
        circle(1253.0f, 75.0f, 5.0f);
        fillColor(bypass ? 250 : 95, bypass ? 120 : 222, bypass ? 128 : 208);
        fill();
        drawText(1266.0f, 68.0f, 10.0f, bypass ? "BYPASSED" : "BYPASS",
                 255, 220, 222);
    }

    void drawAutoKeyAndVoice()
    {
        drawPanel(52.0f, 154.0f, 292.0f, 276.0f);
        drawText(74.0f, 174.0f, 10.0f, "AUTO-KEY", 145, 165, 187);
        const float keyConfidence =
            std::clamp(parameters_[kParameterAutoKeyConfidence], 0.0f, 1.0f);
        const bool keyConfidenceReliable = keyConfidence >= 0.60f;
        beginPath();
        circle(314.0f, 179.0f, 4.0f);
        fillColor(keyConfidenceReliable ? 92 : 240,
                  keyConfidenceReliable ? 222 : 189,
                  keyConfidenceReliable ? 208 : 104);
        fill();
        drawText(74.0f, 198.0f, 10.0f, "Suggestion from recent voiced notes",
                 101, 125, 150);
        beginPath();
        roundedRect(74.0f, 223.0f, 248.0f, 81.0f, 11.0f);
        fillColor(12, 21, 33);
        fill();
        strokeColor(38, 54, 74);
        stroke();
        drawText(91.0f, 238.0f, 8.0f, "SUGGESTED KEY / SCALE", 101, 125, 150);
        char keyTitle[48]{};
        if (keyConfidence >= 0.08f) {
            const int key = std::clamp(
                static_cast<int>(std::lround(parameters_[kParameterAutoKeyKey])), 0, 11);
            const int scale = std::clamp(
                static_cast<int>(std::lround(parameters_[kParameterAutoKeyScale])), 0, 2);
            std::snprintf(keyTitle, sizeof(keyTitle), "%s %s",
                          noteNames[static_cast<std::size_t>(key)],
                          scaleNames[static_cast<std::size_t>(scale)]);
        } else {
            std::snprintf(keyTitle, sizeof(keyTitle), "%s",
                          autoKeyDismissed_ ? "Suggestion dismissed"
                                            : "Need more tonal notes");
        }
        drawText(91.0f, 259.0f, 21.0f, keyTitle, 241, 245, 249);
        char confidenceText[16]{};
        std::snprintf(confidenceText, sizeof(confidenceText), "%.0f%%",
                      keyConfidence * 100.0f);
        drawText(303.0f, 263.0f, 15.0f, confidenceText, 255, 208, 128,
                 ALIGN_RIGHT | ALIGN_TOP);
        beginPath();
        roundedRect(91.0f, 289.0f, 208.0f, 4.0f, 2.0f);
        fillColor(38, 54, 74);
        fill();
        beginPath();
        roundedRect(91.0f, 289.0f, 208.0f * keyConfidence, 4.0f, 2.0f);
        fillColor(232, 182, 95);
        fill();

        drawButton(74.0f, 315.0f, 118.0f, 34.0f, "USE SUGGESTION",
                   keyConfidence >= 0.08f, true);
        drawButton(201.0f, 315.0f, 121.0f, 34.0f, "DISMISS",
                   autoKeyDismissed_, false);
        drawText(74.0f, 359.0f, 9.0f,
                 keyConfidenceReliable ? "Confirm to update the manual Key / Scale."
                                       : "Low confidence — verify before applying.",
                 keyConfidenceReliable ? 101 : 240,
                 keyConfidenceReliable ? 125 : 189,
                 keyConfidenceReliable ? 150 : 104);
        drawText(74.0f, 374.0f, 9.0f,
                 "A suggestion is never applied automatically.",
                 101, 125, 150);

        drawSelector(74.0f, 395.0f, 108.0f, 26.0f, "KEY",
                    noteNames[std::clamp(static_cast<int>(
                        std::lround(parameters_[kParameterKey])), 0, 11)]);
        drawSelector(190.0f, 395.0f, 132.0f, 26.0f, "SCALE",
                    scaleNames[std::clamp(static_cast<int>(
                        std::lround(parameters_[kParameterScale])), 0, 2)]);

        drawPanel(52.0f, 446.0f, 292.0f, 202.0f);
        drawText(74.0f, 466.0f, 10.0f, "VOICE INPUT", 145, 165, 187);
        const float confidence =
            std::clamp(parameters_[kParameterConfidenceMeter], 0.0f, 1.0f);
        beginPath();
        circle(314.0f, 471.0f, 4.0f);
        fillColor(confidence > 0.15f ? 89 : 90,
                  confidence > 0.15f ? 221 : 107,
                  confidence > 0.15f ? 202 : 130);
        fill();
        const bool hasPitch = confidence > 0.15f &&
                              parameters_[kParameterFrequencyMeter] > 0.0f;
        char noteLabel[24] = "--";
        char frequencyLabel[32] = "No reliable pitch";
        char deviationLabel[32] = "-- cents";
        if (hasPitch) {
            const int detected = std::clamp(
                static_cast<int>(std::lround(parameters_[kParameterPitchMeter])), 0, 127);
            std::snprintf(noteLabel, sizeof(noteLabel), "%s%d",
                          noteNames[static_cast<std::size_t>(detected % 12)],
                          detected / 12 - 1);
            std::snprintf(frequencyLabel, sizeof(frequencyLabel), "%.1f Hz",
                          parameters_[kParameterFrequencyMeter]);
            std::snprintf(deviationLabel, sizeof(deviationLabel), "%+.0f cents",
                          parameters_[kParameterCentsMeter]);
        }
        drawText(74.0f, 483.0f, 48.0f, noteLabel, hasPitch ? 241 : 98,
                 hasPitch ? 245 : 121, hasPitch ? 249 : 143);
        drawText(76.0f, 536.0f, 15.0f, frequencyLabel, 96, 225, 211);
        drawText(76.0f, 559.0f, 9.0f, "Detected fundamental estimate", 101, 125, 150);
        drawRule(74.0f, 589.0f, 322.0f);
        drawText(74.0f, 600.0f, 9.0f, "DEVIATION", 101, 125, 150);
        drawText(173.0f, 598.0f, 12.0f, deviationLabel, 255, 208, 128);
        drawText(74.0f, 621.0f, 9.0f, "TRACK CONFIDENCE", 101, 125, 150);
        drawText(320.0f, 621.0f, 9.0f, confidenceTextForVoice(confidence),
                 96, 225, 211, ALIGN_RIGHT | ALIGN_TOP);
    }

    void drawSelector(const float x, const float y, const float width, const float height,
                      const char* title, const char* value)
    {
        beginPath();
        roundedRect(x, y, width, height, 7.0f);
        fillColor(23, 38, 56);
        fill();
        strokeColor(52, 71, 92);
        stroke();
        drawText(x + 12.0f, y + 6.0f, 8.0f, title, 101, 125, 150);
        drawText(x + 69.0f, y + 5.0f, 11.0f, value, 241, 245, 249);
        beginPath();
        moveTo(x + width - 19.0f, y + 9.0f);
        lineTo(x + width - 15.0f, y + 13.0f);
        lineTo(x + width - 11.0f, y + 9.0f);
        strokeColor(141, 162, 184);
        strokeWidth(1.2f);
        stroke();
    }

    void drawDropdown(const float x, const float y, const float width, const float height,
                      const char* value)
    {
        beginPath();
        roundedRect(x, y, width, height, 9.0f);
        fillColor(23, 38, 56);
        fill();
        strokeColor(52, 71, 92);
        stroke();
        drawText(x + 13.0f, y + 10.0f, 10.0f, value, 241, 245, 249);
        beginPath();
        moveTo(x + width - 18.0f, y + 14.0f);
        lineTo(x + width - 14.0f, y + 18.0f);
        lineTo(x + width - 10.0f, y + 14.0f);
        strokeColor(141, 162, 184);
        strokeWidth(1.2f);
        stroke();
    }

    const char* confidenceTextForVoice(const float confidence)
    {
        std::snprintf(voiceConfidenceText_.data(), voiceConfidenceText_.size(), "%.0f%%",
                      confidence * 100.0f);
        return voiceConfidenceText_.data();
    }

    void drawPitchMonitor()
    {
        drawPanel(362.0f, 154.0f, 690.0f, 494.0f);
        drawText(386.0f, 174.0f, 10.0f, "LIVE PITCH MONITOR", 145, 165, 187);
        drawText(1028.0f, 175.0f, 8.0f, "REAL DSP TRACE · NOT AN EDITOR",
                 101, 125, 150, ALIGN_RIGHT | ALIGN_TOP);

        beginPath();
        circle(390.0f, 212.0f, 3.5f);
        fillColor(88, 223, 208);
        fill();
        drawText(400.0f, 205.0f, 9.0f, "DETECTED PITCH", 145, 165, 187);
        beginPath();
        moveTo(518.0f, 212.0f);
        lineTo(541.0f, 212.0f);
        strokeColor(255, 197, 112);
        strokeWidth(2.0f);
        stroke();
        drawText(548.0f, 205.0f, 9.0f, "SCALE TARGET", 145, 165, 187);
        drawText(1028.0f, 205.0f, 9.0f, "3 s HISTORY",
                 101, 125, 150, ALIGN_RIGHT | ALIGN_TOP);

        constexpr float plotLeft = 381.0f;
        constexpr float plotTop = 229.0f;
        constexpr float plotWidth = 651.0f;
        constexpr float plotHeight = 323.0f;
        constexpr float minimumMidi = 48.0f;
        constexpr float maximumMidi = 76.0f;
        beginPath();
        roundedRect(plotLeft, plotTop, plotWidth, plotHeight, 8.0f);
        fillColor(8, 15, 24);
        fill();
        strokeColor(36, 52, 70);
        stroke();

        for (int row = 0; row <= 8; ++row) {
            const float y = plotTop + row * (plotHeight / 8.0f);
            beginPath();
            moveTo(plotLeft, y);
            lineTo(plotLeft + plotWidth, y);
            strokeColor(29, 43, 59);
            strokeWidth(1.0f);
            stroke();
            const int midi = 76 - row * 3;
            char label[12]{};
            std::snprintf(label, sizeof(label), "%s%d",
                          noteNames[static_cast<std::size_t>((midi % 12 + 12) % 12)],
                          midi / 12 - 1);
            drawText(plotLeft + 9.0f, y + 3.0f, 9.0f, label, 101, 125, 150);
        }
        for (int column = 0; column <= 10; ++column) {
            const float x = plotLeft + column * (plotWidth / 10.0f);
            beginPath();
            moveTo(x, plotTop);
            lineTo(x, plotTop + plotHeight);
            strokeColor(26, 39, 54);
            strokeWidth(1.0f);
            stroke();
        }

        const bool hasHistory = historyCount_ > 0;
        if (hasHistory) {
            drawHistoryPath(false, plotLeft, plotTop, plotWidth, plotHeight,
                            minimumMidi, maximumMidi);
            drawHistoryPath(true, plotLeft, plotTop, plotWidth, plotHeight,
                            minimumMidi, maximumMidi);
        } else {
            drawText(plotLeft + plotWidth * 0.5f, plotTop + plotHeight * 0.5f,
                     13.0f, "Waiting for a stable voiced pitch", 101, 125, 150,
                     ALIGN_CENTER | ALIGN_MIDDLE);
        }
        drawText(plotLeft + 40.0f, plotTop + plotHeight + 10.0f, 8.0f, "−3 s",
                 101, 125, 150);
        drawText(plotLeft + plotWidth - 4.0f, plotTop + plotHeight + 10.0f, 8.0f, "NOW",
                 101, 125, 150, ALIGN_RIGHT | ALIGN_TOP);

        beginPath();
        roundedRect(381.0f, 581.0f, 651.0f, 45.0f, 10.0f);
        fillColor(12, 21, 33);
        fill();
        strokeColor(38, 54, 74);
        stroke();
        drawText(399.0f, 592.0f, 8.0f, "CURRENT CORRECTION", 101, 125, 150);
        const float confidence =
            std::clamp(parameters_[kParameterConfidenceMeter], 0.0f, 1.0f);
        char detected[16] = "--";
        char target[16] = "--";
        if (confidence > 0.15f) {
            const int sourceNote = std::clamp(
                static_cast<int>(std::lround(parameters_[kParameterPitchMeter])), 0, 127);
            const int targetNote = std::clamp(
                static_cast<int>(std::lround(parameters_[kParameterTargetNoteMeter])), 0, 127);
            std::snprintf(detected, sizeof(detected), "%s%d",
                          noteNames[static_cast<std::size_t>(sourceNote % 12)],
                          sourceNote / 12 - 1);
            std::snprintf(target, sizeof(target), "%s%d",
                          noteNames[static_cast<std::size_t>(targetNote % 12)],
                          targetNote / 12 - 1);
        }
        drawText(399.0f, 607.0f, 11.0f, detected, 241, 245, 249);
        drawText(433.0f, 607.0f, 10.0f, target, 255, 208, 128);
        drawText(503.0f, 607.0f, 9.0f, "target note", 145, 165, 187);
        beginPath();
        moveTo(623.0f, 604.0f);
        lineTo(646.0f, 604.0f);
        strokeColor(88, 223, 208);
        strokeWidth(2.0f);
        stroke();
        drawText(653.0f, 598.0f, 9.0f, "input pitch", 101, 125, 150);
        beginPath();
        moveTo(747.0f, 604.0f);
        lineTo(770.0f, 604.0f);
        strokeColor(255, 197, 112);
        strokeWidth(2.0f);
        stroke();
        drawText(777.0f, 598.0f, 9.0f, "target path", 101, 125, 150);
        drawText(1014.0f, 598.0f, 8.0f, "History monitor · no note editing",
                 101, 125, 150, ALIGN_RIGHT | ALIGN_TOP);
    }

    void drawHistoryPath(const bool target, const float left, const float top,
                         const float width, const float height,
                         const float minimumMidi, const float maximumMidi)
    {
        if (historyCount_ < 2)
            return;
        bool drawing = false;
        for (std::size_t i = 0; i < historyCount_; ++i) {
            const std::size_t oldest =
                (historyWrite_ + pitchHistorySize - historyCount_) % pitchHistorySize;
            const auto& point = pitchHistory_[(oldest + i) % pitchHistorySize];
            if (point.confidence < 0.15f) {
                drawing = false;
                continue;
            }
            const float midi = target ? point.targetMidi : point.detectedMidi;
            const float normalized = std::clamp(
                (midi - minimumMidi) / (maximumMidi - minimumMidi), 0.0f, 1.0f);
            const float x = left + (static_cast<float>(i) /
                                    static_cast<float>(historyCount_ - 1)) * width;
            const float y = top + height * (1.0f - normalized);
            if (!drawing) {
                beginPath();
                moveTo(x, y);
                drawing = true;
            } else {
                lineTo(x, y);
            }
        }
        if (drawing) {
            strokeColor(target ? 255 : 88, target ? 197 : 223, target ? 112 : 208);
            strokeWidth(target ? 1.8f : 2.4f);
            stroke();
        }
    }

    void appendPitchHistory()
    {
        PitchPoint point;
        point.confidence = std::clamp(parameters_[kParameterConfidenceMeter], 0.0f, 1.0f);
        if (point.confidence > 0.15f &&
            parameters_[kParameterFrequencyMeter] > 0.0f &&
            parameters_[kParameterTargetFrequencyMeter] > 0.0f) {
            const float reference = std::clamp(parameters_[kParameterReferenceTuning],
                                               420.0f, 460.0f);
            point.detectedMidi = static_cast<float>(mixaura::PitchCorrector::frequencyToMidi(
                parameters_[kParameterFrequencyMeter], reference));
            point.targetMidi = static_cast<float>(mixaura::PitchCorrector::frequencyToMidi(
                parameters_[kParameterTargetFrequencyMeter], reference));
        } else {
            point.confidence = 0.0f;
        }
        pitchHistory_[historyWrite_] = point;
        historyWrite_ = (historyWrite_ + 1) % pitchHistorySize;
        historyCount_ = std::min(historyCount_ + 1, pitchHistorySize);
    }

    void drawPresetControls()
    {
        drawPanel(1070.0f, 154.0f, 318.0f, 494.0f);
        drawText(1092.0f, 174.0f, 10.0f, "PRESETS", 145, 165, 187);
        drawButton(1300.0f, 165.0f, 66.0f, 27.0f, "SAVE +", false, true);
        const std::array<float, 4> tabWidths{{67.0f, 68.0f, 74.0f, 65.0f}};
        const std::array<float, 4> tabPositions{{1092.0f, 1162.0f, 1233.0f, 1310.0f}};
        for (int i = 0; i < 4; ++i)
            drawButton(tabPositions[static_cast<std::size_t>(i)], 198.0f,
                       tabWidths[static_cast<std::size_t>(i)], 24.0f,
                       categoryNames[static_cast<std::size_t>(i)],
                       !showUserPresets_ && selectedCategory_ == i, true);

        if (showUserPresets_)
            drawUserPresetList();
        else
            drawFactoryPresetList();

        drawRule(1092.0f, 331.0f, 1366.0f);
        drawText(1092.0f, 341.0f, 8.0f, "PRIMARY CONTROLS", 101, 125, 150);
        drawParameterSlider(1092.0f, 1366.0f, 383.0f,
                            kParameterCorrection, "CORRECTION AMOUNT",
                            parameters_[kParameterCorrection], 0.0f, 100.0f, false);
        const float retune = std::clamp(parameters_[kParameterRetune], 5.0f, 200.0f);
        drawParameterSlider(1092.0f, 1366.0f, 427.0f,
                            kParameterRetune, "RETUNE SPEED", retune,
                            5.0f, 200.0f, false, true);
        drawParameterSlider(1092.0f, 1366.0f, 471.0f,
                            kParameterHumanize, "HUMANIZE",
                            parameters_[kParameterHumanize], 0.0f, 100.0f, true);
        drawText(1092.0f, 489.0f, 8.0f, "Softens sustained-note convergence",
                 101, 125, 150);

        beginPath();
        roundedRect(1092.0f, 507.0f, 274.0f, 115.0f, 10.0f);
        fillColor(13, 23, 36);
        fill();
        strokeColor(38, 55, 76);
        stroke();
        drawText(1108.0f, 522.0f, 8.0f, "PRESET BROWSER", 101, 125, 150);
        drawText(1108.0f, 543.0f, 8.0f,
                 "Natural · Modern · Aggressive · Voice", 145, 165, 187);
        drawText(1108.0f, 562.0f, 8.0f,
                 "Each preset recalls DSP parameter values.", 101, 125, 150);
        drawRule(1108.0f, 577.0f, 1350.0f);
        drawText(1108.0f, 589.0f, 8.0f, "Browse user slots", 96, 225, 211);
        drawText(1350.0f, 589.0f, 8.0f, "saved in host state",
                 101, 125, 150, ALIGN_RIGHT | ALIGN_TOP);
    }

    void drawFactoryPresetList()
    {
        const int start = selectedCategory_ * 4;
        const int count = selectedCategory_ == 3 ? 6 : 4;
        for (int row = 0; row < count; ++row) {
            const int index = start + row;
            const float y = selectedCategory_ == 3
                                ? 227.0f + row * 17.0f
                                : 230.0f + row * 22.0f;
            const bool selected =
                static_cast<int>(std::lround(parameters_[kParameterPreset])) == index;
            if (selected) {
                beginPath();
                roundedRect(1092.0f, y - 1.0f, 274.0f, 19.0f, 6.0f);
                fillColor(26, 57, 64);
                fill();
                strokeColor(54, 126, 120);
                stroke();
                drawText(1115.0f, y + 3.0f, 9.0f,
                         mixaura::factoryPresets[static_cast<std::size_t>(index)].name,
                         241, 245, 249);
                drawText(1354.0f, y + 3.0f, 7.0f, "SELECTED", 96, 225, 211,
                         ALIGN_RIGHT | ALIGN_TOP);
            } else {
                drawText(1104.0f, y + 3.0f, 9.0f,
                         mixaura::factoryPresets[static_cast<std::size_t>(index)].name,
                         145, 165, 187);
            }
        }
    }

    void drawUserPresetList()
    {
        for (std::size_t slot = 0; slot < userPresetNames_.size(); ++slot) {
            const float y = 232.0f + static_cast<float>(slot) * 23.0f;
            const bool selected =
                static_cast<int>(std::lround(parameters_[kParameterPreset])) ==
                mixaura::firstUserPresetIndex + static_cast<int>(slot);
            char rowLabel[48]{};
            std::snprintf(rowLabel, sizeof(rowLabel), "User %zu  ·  %s",
                          slot + 1, userPresetValid_[slot] ? userPresetNames_[slot].data()
                                                          : "Empty");
            if (selected) {
                beginPath();
                roundedRect(1092.0f, y - 3.0f, 274.0f, 20.0f, 6.0f);
                fillColor(26, 57, 64);
                fill();
                strokeColor(54, 126, 120);
                stroke();
            }
            drawText(1104.0f, y, 9.0f, rowLabel,
                     userPresetValid_[slot] ? 145 : 91,
                     userPresetValid_[slot] ? 165 : 111,
                     userPresetValid_[slot] ? 187 : 132);
        }
    }

    void drawParameterSlider(const float left, const float right, const float y,
                             const uint32_t parameter, const char* title, const float value,
                             const float minimum, const float maximum,
                             const bool warm, const bool logarithmic = false)
    {
        char valueText[24]{};
        if (parameter == kParameterRetune)
            std::snprintf(valueText, sizeof(valueText), "%.0f ms", value);
        else
            std::snprintf(valueText, sizeof(valueText), "%.0f%%", value);
        drawText(left, y - 31.0f, 9.0f, title, 145, 165, 187);
        drawText(right - 2.0f, y - 31.0f, 10.0f, valueText,
                 warm ? 255 : 96, warm ? 208 : 225, warm ? 128 : 211,
                 ALIGN_RIGHT | ALIGN_TOP);
        float normalized = (value - minimum) / (maximum - minimum);
        if (logarithmic) {
            normalized = std::log(value / minimum) / std::log(maximum / minimum);
        }
        normalized = std::clamp(normalized, 0.0f, 1.0f);
        beginPath();
        roundedRect(left, y, right - left, 7.0f, 3.5f);
        fillColor(39, 56, 76);
        fill();
        beginPath();
        roundedRect(left, y, (right - left) * normalized, 7.0f, 3.5f);
        fillColor(warm ? 229 : 83, warm ? 183 : 220, warm ? 103 : 204);
        fill();
        const float knob = left + (right - left) * normalized;
        beginPath();
        circle(knob, y + 3.5f, 8.0f);
        fillColor(warm ? 255 : 232, warm ? 242 : 244, warm ? 214 : 244);
        fill();
        strokeColor(warm ? 237 : 87, warm ? 189 : 221, warm ? 106 : 205);
        strokeWidth(1.8f);
        stroke();
    }

    void drawScaleMap()
    {
        drawPanel(52.0f, 668.0f, 498.0f, 156.0f);
        drawText(73.0f, 687.0f, 10.0f, "SCALE MAP", 145, 165, 187);
        drawText(73.0f, 707.0f, 9.0f,
                 "Allowed notes highlighted · active tonic outlined",
                 101, 125, 150);
        const int key = std::clamp(
            static_cast<int>(std::lround(parameters_[kParameterKey])), 0, 11);
        const int scale = std::clamp(
            static_cast<int>(std::lround(parameters_[kParameterScale])), 0, 2);
        const int targetClass =
            std::clamp(static_cast<int>(std::lround(parameters_[kParameterTargetNoteMeter])),
                       0, 127) % 12;
        const bool hasTarget = parameters_[kParameterConfidenceMeter] > 0.15f;
        static constexpr std::array<int, 7> major{{0, 2, 4, 5, 7, 9, 11}};
        static constexpr std::array<int, 7> minor{{0, 2, 3, 5, 7, 8, 10}};
        for (int pitchClass = 0; pitchClass < 12; ++pitchClass) {
            const float x = 72.0f + pitchClass * 39.0f;
            bool allowed = scale == 0;
            if (scale == 1 || scale == 2) {
                const int degree = (pitchClass - key + 12) % 12;
                const auto& notes = scale == 1 ? major : minor;
                allowed = std::find(notes.begin(), notes.end(), degree) != notes.end();
            }
            const bool tonic = pitchClass == key;
            const bool activeTarget = hasTarget && pitchClass == targetClass;
            beginPath();
            roundedRect(x, 737.0f, 37.0f, 61.0f, 5.0f);
            if (tonic)
                fillColor(23, 64, 61);
            else if (allowed)
                fillColor(26, 48, 64);
            else
                fillColor(17, 26, 39);
            fill();
            strokeColor(activeTarget ? 255 : tonic ? 87 : allowed ? 61 : 41,
                        activeTarget ? 197 : tonic ? 220 : allowed ? 89 : 57,
                        activeTarget ? 112 : tonic ? 204 : allowed ? 109 : 77);
            strokeWidth(activeTarget || tonic ? 1.4f : 1.0f);
            stroke();
            drawText(x + 18.5f, 761.0f, 8.0f,
                     noteNames[static_cast<std::size_t>(pitchClass)],
                     tonic ? 101 : allowed ? 168 : 83,
                     tonic ? 226 : allowed ? 190 : 108,
                     tonic ? 210 : allowed ? 207 : 129,
                     ALIGN_CENTER | ALIGN_TOP);
        }
    }

    void drawAdvancedControls()
    {
        drawPanel(568.0f, 668.0f, 820.0f, 156.0f);
        drawText(590.0f, 687.0f, 10.0f, "ADVANCED CONTROLS", 145, 165, 187);
        drawButton(1266.0f, 680.0f, 100.0f, 24.0f,
                   advancedExpanded_ ? "EXPANDED  ⌃" : "COLLAPSED  ⌄",
                   advancedExpanded_, true);
        drawRule(590.0f, 711.0f, 1366.0f);
        if (!advancedExpanded_)
            return;

        drawText(590.0f, 727.0f, 8.0f, "FORMANT PRESERVE", 101, 125, 150);
        const bool formants = parameters_[kParameterFormantPreserve] >= 0.5f;
        beginPath();
        roundedRect(590.0f, 749.0f, 107.0f, 34.0f, 9.0f);
        fillColor(formants ? 23 : 37, formants ? 64 : 39, formants ? 61 : 46);
        fill();
        strokeColor(formants ? 78 : 90, formants ? 216 : 73, formants ? 200 : 85);
        stroke();
        drawText(605.0f, 761.0f, 9.0f, formants ? "ON" : "OFF",
                 formants ? 96 : 150, formants ? 225 : 168, formants ? 211 : 187);
        beginPath();
        circle(formants ? 677.0f : 610.0f, 766.0f, 9.0f);
        fillColor(formants ? 101 : 181, formants ? 226 : 190, formants ? 210 : 197);
        fill();
        drawText(590.0f, 798.0f, 8.0f, "PSOLA source-envelope path",
                 101, 125, 150);

        drawVerticalRule(712.0f, 727.0f, 810.0f);
        drawParameterSlider(731.0f, 837.0f, 761.0f,
                            kParameterFlexTune, "FLEX TUNE",
                            parameters_[kParameterFlexTune], 0.0f, 50.0f, true);
        drawText(731.0f, 798.0f, 8.0f, "Tolerance before tuning", 101, 125, 150);
        drawVerticalRule(852.0f, 727.0f, 810.0f);

        drawText(871.0f, 727.0f, 8.0f, "REFERENCE TUNING", 101, 125, 150);
        char referenceLabel[32]{};
        std::snprintf(referenceLabel, sizeof(referenceLabel), "A4 = %.0f Hz",
                      parameters_[kParameterReferenceTuning]);
        drawDropdown(871.0f, 749.0f, 132.0f, 34.0f, referenceLabel);
        drawText(871.0f, 798.0f, 8.0f, "Click to step A4 reference", 101, 125, 150);
        drawVerticalRule(1018.0f, 727.0f, 810.0f);

        drawText(1037.0f, 727.0f, 8.0f, "VOICE RANGE", 101, 125, 150);
        const int range = std::clamp(
            static_cast<int>(std::lround(parameters_[kParameterVoiceRange])), 0, 3);
        drawDropdown(1037.0f, 749.0f, 128.0f, 34.0f,
                     voiceRangeNames[static_cast<std::size_t>(range)]);
        drawText(1037.0f, 798.0f, 8.0f, "Detector search band", 101, 125, 150);
        drawVerticalRule(1180.0f, 727.0f, 810.0f);

        drawParameterSlider(1199.0f, 1366.0f, 761.0f,
                            kParameterVibratoPreserve, "VIBRATO PRESERVE",
                            parameters_[kParameterVibratoPreserve],
                            0.0f, 100.0f, true);
        drawText(1199.0f, 798.0f, 8.0f, "Retains periodic pitch movement",
                 101, 125, 150);
    }

    void drawFooter()
    {
        beginPath();
        circle(77.0f, 850.0f, 3.5f);
        fillColor(88, 223, 208);
        fill();
        char sampleRateText[24]{};
        std::snprintf(sampleRateText, sizeof(sampleRateText), "%.1f kHz",
                      getSampleRate() / 1000.0);
        drawText(90.0f, 846.0f, 9.0f, sampleRateText, 101, 125, 150);
        drawText(174.0f, 846.0f, 9.0f, "60 ms algorithmic latency",
                 101, 125, 150);
        drawText(1380.0f, 846.0f, 9.0f,
                 "LIVE METERS · MONITOR ONLY · NO MANUAL NOTE EDITING",
                 101, 125, 150, ALIGN_RIGHT | ALIGN_TOP);
    }

    bool handleHeaderClick(const float x, const float y)
    {
        if (inside(x, y, 344.0f, 48.0f, 206.0f, 55.0f)) {
            if (showUserPresets_) {
                selectedCategory_ = 0;
                showUserPresets_ = false;
            }
            const int start = selectedCategory_ * 4;
            const int count = selectedCategory_ == 3 ? 6 : 4;
            const int current = static_cast<int>(
                std::lround(parameters_[kParameterPreset]));
            const int next = current >= start && current < start + count
                                 ? start + ((current - start + 1) % count)
                                 : start;
            applyFactoryPreset(next);
            return true;
        }
        if (inside(x, y, 1233.0f, 52.0f, 117.0f, 46.0f)) {
            setControl(kParameterBypass,
                       parameters_[kParameterBypass] >= 0.5f ? 0.0f : 1.0f);
            return true;
        }
        return false;
    }

    bool handleModeClick(const float x, const float y)
    {
        if (y < 65.0f || y > 103.0f || x < 574.0f || x >= 884.0f)
            return false;
        const int mode = std::clamp(static_cast<int>((x - 574.0f) / 105.0f), 0, 2);
        setControl(kParameterCorrectionMode, static_cast<float>(mode));
        return true;
    }

    bool handleAutoKeyClick(const float x, const float y)
    {
        if (inside(x, y, 74.0f, 315.0f, 118.0f, 34.0f)) {
            const float confidence =
                std::clamp(parameters_[kParameterAutoKeyConfidence], 0.0f, 1.0f);
            if (confidence >= 0.08f) {
                setControl(kParameterKey, parameters_[kParameterAutoKeyKey]);
                setControl(kParameterScale, parameters_[kParameterAutoKeyScale]);
                autoKeyDismissed_ = false;
            }
            return true;
        }
        if (inside(x, y, 201.0f, 315.0f, 121.0f, 34.0f)) {
            autoKeyDismissed_ = true;
            repaint();
            return true;
        }
        if (inside(x, y, 74.0f, 395.0f, 108.0f, 26.0f)) {
            const int key = (static_cast<int>(std::lround(parameters_[kParameterKey])) + 1) % 12;
            setControl(kParameterKey, static_cast<float>(key));
            return true;
        }
        if (inside(x, y, 190.0f, 395.0f, 132.0f, 26.0f)) {
            const int scale = (static_cast<int>(std::lround(parameters_[kParameterScale])) + 1) % 3;
            setControl(kParameterScale, static_cast<float>(scale));
            return true;
        }
        return false;
    }

    bool handlePresetClick(const float x, const float y)
    {
        if (inside(x, y, 1300.0f, 165.0f, 66.0f, 27.0f)) {
            saveUserPreset();
            return true;
        }
        if (inside(x, y, 1092.0f, 198.0f, 67.0f, 24.0f)) {
            selectedCategory_ = 0;
            showUserPresets_ = false;
            repaint();
            return true;
        }
        if (inside(x, y, 1162.0f, 198.0f, 68.0f, 24.0f)) {
            selectedCategory_ = 1;
            showUserPresets_ = false;
            repaint();
            return true;
        }
        if (inside(x, y, 1233.0f, 198.0f, 74.0f, 24.0f)) {
            selectedCategory_ = 2;
            showUserPresets_ = false;
            repaint();
            return true;
        }
        if (inside(x, y, 1310.0f, 198.0f, 65.0f, 24.0f)) {
            selectedCategory_ = 3;
            showUserPresets_ = false;
            repaint();
            return true;
        }
        if (inside(x, y, 1108.0f, 579.0f, 242.0f, 28.0f)) {
            showUserPresets_ = !showUserPresets_;
            repaint();
            return true;
        }
        if (inside(x, y, 1092.0f, 227.0f, 274.0f, 99.0f)) {
            if (showUserPresets_) {
                const std::size_t slot = std::min<std::size_t>(
                    static_cast<std::size_t>((y - 230.0f) / 23.0f), 3);
                if (userPresetValid_[slot])
                    applyUserPreset(slot);
            } else {
                const int row = selectedCategory_ == 3
                                    ? static_cast<int>((y - 227.0f) / 17.0f)
                                    : static_cast<int>((y - 230.0f) / 22.0f);
                const int count = selectedCategory_ == 3 ? 6 : 4;
                if (row >= 0 && row < count)
                    applyFactoryPreset(selectedCategory_ * 4 + row);
            }
            return true;
        }
        return false;
    }

    bool handleScaleClick(const float x, const float y)
    {
        if (!inside(x, y, 72.0f, 737.0f, 468.0f, 61.0f))
            return false;
        const int key = std::clamp(static_cast<int>((x - 72.0f) / 39.0f), 0, 11);
        setControl(kParameterKey, static_cast<float>(key));
        return true;
    }

    bool handleAdvancedClick(const float x, const float y)
    {
        if (inside(x, y, 1266.0f, 680.0f, 100.0f, 24.0f)) {
            advancedExpanded_ = !advancedExpanded_;
            repaint();
            return true;
        }
        if (!advancedExpanded_)
            return false;
        if (inside(x, y, 590.0f, 749.0f, 107.0f, 34.0f)) {
            setControl(kParameterFormantPreserve,
                       parameters_[kParameterFormantPreserve] >= 0.5f ? 0.0f : 1.0f);
            return true;
        }
        if (inside(x, y, 731.0f, 742.0f, 106.0f, 28.0f)) {
            beginDrag(kParameterFlexTune, x, 731.0f, 837.0f, 0.0f, 50.0f, false);
            return true;
        }
        if (inside(x, y, 871.0f, 749.0f, 132.0f, 34.0f)) {
            const std::array<float, 5> tunings{{432.0f, 438.0f, 440.0f, 442.0f, 444.0f}};
            const auto current = std::min_element(
                tunings.begin(), tunings.end(), [this](const float a, const float b) {
                    return std::abs(a - parameters_[kParameterReferenceTuning]) <
                           std::abs(b - parameters_[kParameterReferenceTuning]);
                });
            const std::size_t next =
                (static_cast<std::size_t>(current - tunings.begin()) + 1) % tunings.size();
            setControl(kParameterReferenceTuning, tunings[next]);
            return true;
        }
        if (inside(x, y, 1037.0f, 749.0f, 128.0f, 34.0f)) {
            const int range =
                (static_cast<int>(std::lround(parameters_[kParameterVoiceRange])) + 1) % 4;
            setControl(kParameterVoiceRange, static_cast<float>(range));
            return true;
        }
        if (inside(x, y, 1199.0f, 742.0f, 167.0f, 28.0f)) {
            beginDrag(kParameterVibratoPreserve, x, 1199.0f, 1366.0f, 0.0f, 100.0f, false);
            return true;
        }
        if (inside(x, y, 1092.0f, 352.0f, 274.0f, 130.0f)) {
            if (inside(x, y, 1092.0f, 352.0f, 274.0f, 39.0f)) {
                beginDrag(kParameterCorrection, x, 1092.0f, 1366.0f, 0.0f, 100.0f, false);
                return true;
            }
            if (inside(x, y, 1092.0f, 396.0f, 274.0f, 39.0f)) {
                beginDrag(kParameterRetune, x, 1092.0f, 1366.0f, 5.0f, 200.0f, true);
                return true;
            }
            if (inside(x, y, 1092.0f, 440.0f, 274.0f, 39.0f)) {
                beginDrag(kParameterHumanize, x, 1092.0f, 1366.0f, 0.0f, 100.0f, false);
                return true;
            }
        }
        return false;
    }

    void beginDrag(const uint32_t parameter, const float x,
                   const float left, const float right,
                   const float minimum, const float maximum, const bool logarithmic)
    {
        draggingParameter_ = static_cast<int>(parameter);
        dragMinimum_ = minimum;
        dragMaximum_ = maximum;
        dragLogarithmic_ = logarithmic;
        editParameter(parameter, true);
        dragTo(x, left, right);
    }

    void dragTo(const float x)
    {
        float left = 1092.0f;
        float right = 1366.0f;
        if (draggingParameter_ == kParameterFlexTune) {
            left = 731.0f;
            right = 837.0f;
        } else if (draggingParameter_ == kParameterVibratoPreserve) {
            left = 1199.0f;
            right = 1366.0f;
        }
        dragTo(x, left, right);
    }

    void dragTo(const float x, const float left, const float right)
    {
        float normalized = std::clamp((x - left) / (right - left), 0.0f, 1.0f);
        float value = dragMinimum_ + normalized * (dragMaximum_ - dragMinimum_);
        if (dragLogarithmic_)
            value = dragMinimum_ * std::pow(dragMaximum_ / dragMinimum_, normalized);
        setControlValue(draggingParameter_, value);
    }

    void setControl(const uint32_t parameter, const float value)
    {
        editParameter(parameter, true);
        parameters_[parameter] = value;
        setParameterValue(parameter, value);
        editParameter(parameter, false);
        repaint();
    }

    void setControlValue(const int parameter, const float value)
    {
        if (parameter < 0)
            return;
        parameters_[static_cast<std::size_t>(parameter)] = value;
        setParameterValue(static_cast<uint32_t>(parameter), value);
        repaint();
    }

    void applyFactoryPreset(const int presetIndex)
    {
        if (presetIndex < 0 ||
            presetIndex >= static_cast<int>(mixaura::factoryPresets.size()))
            return;
        const auto& preset = mixaura::factoryPresets[static_cast<std::size_t>(presetIndex)];
        setControl(kParameterCorrection, preset.correction * 100.0f);
        setControl(kParameterRetune, preset.retuneMilliseconds);
        setControl(kParameterHumanize, preset.humanize * 100.0f);
        setControl(kParameterVibratoPreserve, preset.vibratoPreserve * 100.0f);
        setControl(kParameterCorrectionMode, static_cast<float>(preset.mode));
        setControl(kParameterFlexTune, preset.flexTuneCents);
        setControl(kParameterFormantPreserve, preset.formantPreserve ? 1.0f : 0.0f);
        setControl(kParameterVoiceRange, static_cast<float>(preset.voiceRange));
        setControl(kParameterPreset, static_cast<float>(presetIndex));
        showUserPresets_ = false;
    }

    void applyUserPreset(const std::size_t slot)
    {
        if (slot >= userPresetValid_.size() || !userPresetValid_[slot])
            return;
        const auto& values = userPresetValues_[slot];
        setControl(kParameterCorrection, values[0]);
        setControl(kParameterRetune, values[1]);
        setControl(kParameterKey, values[2]);
        setControl(kParameterScale, values[3]);
        setControl(kParameterBypass, values[4]);
        setControl(kParameterHumanize, values[5]);
        setControl(kParameterVibratoPreserve, values[6]);
        setControl(kParameterCorrectionMode, values[7]);
        setControl(kParameterFlexTune, values[8]);
        setControl(kParameterFormantPreserve, values[9]);
        setControl(kParameterReferenceTuning, values[10]);
        setControl(kParameterVoiceRange, values[11]);
        setControl(kParameterPreset,
                   static_cast<float>(mixaura::firstUserPresetIndex +
                                      static_cast<int>(slot)));
        showUserPresets_ = true;
    }

    void saveUserPreset()
    {
        const std::size_t slot = nextUserPresetSlot_ % mixaura::userPresetCount;
        auto& values = userPresetValues_[slot];
        values[0] = parameters_[kParameterCorrection];
        values[1] = parameters_[kParameterRetune];
        values[2] = parameters_[kParameterKey];
        values[3] = parameters_[kParameterScale];
        values[4] = parameters_[kParameterBypass];
        values[5] = parameters_[kParameterHumanize];
        values[6] = parameters_[kParameterVibratoPreserve];
        values[7] = parameters_[kParameterCorrectionMode];
        values[8] = parameters_[kParameterFlexTune];
        values[9] = parameters_[kParameterFormantPreserve];
        values[10] = parameters_[kParameterReferenceTuning];
        values[11] = parameters_[kParameterVoiceRange];
        userPresetValid_[slot] = true;
        std::snprintf(userPresetNames_[slot].data(), userPresetNames_[slot].size(),
                      "Custom Mix %zu", slot + 1);

        char serialized[256]{};
        std::snprintf(serialized, sizeof(serialized),
                      "%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g,%.7g",
                      values[0], values[1], values[2], values[3], values[4], values[5],
                      values[6], values[7], values[8], values[9], values[10], values[11]);
        setState(userPresetStateKeys[slot], serialized);
        nextUserPresetSlot_ = (slot + 1) % mixaura::userPresetCount;
        setControl(kParameterPreset, static_cast<float>(
            mixaura::firstUserPresetIndex + static_cast<int>(slot)));
        showUserPresets_ = true;
    }

    static int userPresetSlot(const char* key) noexcept
    {
        if (key == nullptr)
            return -1;
        for (std::size_t i = 0; i < userPresetStateKeys.size(); ++i) {
            if (std::strcmp(key, userPresetStateKeys[i]) == 0)
                return static_cast<int>(i);
        }
        return -1;
    }

    void parseUserPreset(const std::size_t slot, const char* value)
    {
        if (slot >= userPresetValues_.size())
            return;
        if (value == nullptr || value[0] == '\0') {
            userPresetValid_[slot] = false;
            return;
        }
        auto& values = userPresetValues_[slot];
        int consumed = 0;
        const int count = std::sscanf(
            value, "%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f,%f%n",
            &values[0], &values[1], &values[2], &values[3], &values[4], &values[5],
            &values[6], &values[7], &values[8], &values[9], &values[10], &values[11],
            &consumed);
        if (count != static_cast<int>(values.size()) || value[consumed] != '\0') {
            userPresetValid_[slot] = false;
            return;
        }
        for (const float item : values) {
            if (!std::isfinite(item)) {
                userPresetValid_[slot] = false;
                return;
            }
        }
        values[0] = std::clamp(values[0], 0.0f, 100.0f);
        values[1] = std::clamp(values[1], 5.0f, 200.0f);
        values[2] = std::clamp(std::round(values[2]), 0.0f, 11.0f);
        values[3] = std::clamp(std::round(values[3]), 0.0f, 2.0f);
        values[4] = values[4] >= 0.5f ? 1.0f : 0.0f;
        values[5] = std::clamp(values[5], 0.0f, 100.0f);
        values[6] = std::clamp(values[6], 0.0f, 100.0f);
        values[7] = std::clamp(std::round(values[7]), 0.0f, 2.0f);
        values[8] = std::clamp(values[8], 0.0f, 50.0f);
        values[9] = values[9] >= 0.5f ? 1.0f : 0.0f;
        values[10] = std::clamp(values[10], 420.0f, 460.0f);
        values[11] = std::clamp(std::round(values[11]), 0.0f, 3.0f);
        userPresetValid_[slot] = true;
        std::snprintf(userPresetNames_[slot].data(), userPresetNames_[slot].size(),
                      "Custom Mix %zu", slot + 1);
    }

    const char* userPresetName(const int slot)
    {
        if (slot < 0 || slot >= mixaura::userPresetCount)
            return "User Preset";
        const auto index = static_cast<std::size_t>(slot);
        return userPresetValid_[index] ? userPresetNames_[index].data() : "Empty User Slot";
    }

    std::array<float, kParameterCount> parameters_{};
    std::array<PitchPoint, pitchHistorySize> pitchHistory_{};
    std::array<std::array<float, 12>, mixaura::userPresetCount> userPresetValues_ =
        userPresetDefaults;
    std::array<std::array<char, 32>, mixaura::userPresetCount> userPresetNames_{};
    std::array<bool, mixaura::userPresetCount> userPresetValid_{};
    std::array<char, 16> voiceConfidenceText_{};
    std::size_t historyWrite_ = 0;
    std::size_t historyCount_ = 0;
    std::size_t nextUserPresetSlot_ = 0;
    int selectedCategory_ = 0;
    int draggingParameter_ = -1;
    float dragMinimum_ = 0.0f;
    float dragMaximum_ = 1.0f;
    bool dragLogarithmic_ = false;
    bool advancedExpanded_ = true;
    bool showUserPresets_ = false;
    bool autoKeyDismissed_ = false;
};

UI* createUI()
{
    return new MixXaurAutoTuneUI();
}

END_NAMESPACE_DISTRHO
