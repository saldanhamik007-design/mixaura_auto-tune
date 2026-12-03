#include "DistrhoUI.hpp"
#include "DistrhoPluginInfo.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

START_NAMESPACE_DISTRHO

class MixXaurAutoTuneUI final : public UI
{
public:
    MixXaurAutoTuneUI()
        : UI(DISTRHO_UI_DEFAULT_WIDTH, DISTRHO_UI_DEFAULT_HEIGHT)
    {
        parameters_[kParameterCorrection] = 100.0f;
        parameters_[kParameterRetune] = 35.0f;
        parameters_[kParameterKey] = 0.0f;
        parameters_[kParameterScale] = 0.0f;
        parameters_[kParameterBypass] = 0.0f;
        parameters_[kParameterHumanize] = 0.0f;
        setGeometryConstraints(850, 527, true, true);
        loadSharedResources();
    }

protected:
    void parameterChanged(uint32_t index, float value) override
    {
        if (index >= parameters_.size())
            return;
        parameters_[index] = value;
        repaint();
    }

    void onNanoDisplay() override
    {
        const float sx = static_cast<float>(getWidth()) / designWidth;
        const float sy = static_cast<float>(getHeight()) / designHeight;
        save();
        scale(sx, sy);

        beginPath();
        rect(0.0f, 0.0f, designWidth, designHeight);
        fillColor(9, 14, 24);
        fill();

        drawHeader();
        drawPitchMonitor();
        drawControls();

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

        if (inside(x, y, 68.0f, 454.0f, 150.0f, 48.0f)) {
            const int key = (static_cast<int>(std::lround(parameters_[kParameterKey])) + 1) % 12;
            changeParameter(kParameterKey, static_cast<float>(key));
            return true;
        }
        if (inside(x, y, 245.0f, 454.0f, 170.0f, 48.0f)) {
            const int scaleValue =
                (static_cast<int>(std::lround(parameters_[kParameterScale])) + 1) % 3;
            changeParameter(kParameterScale, static_cast<float>(scaleValue));
            return true;
        }
        if (inside(x, y, 850.0f, 16.0f, 100.0f, 38.0f)) {
            const float bypass = parameters_[kParameterBypass] >= 0.5f ? 0.0f : 1.0f;
            changeParameter(kParameterBypass, bypass);
            return true;
        }
        if (inside(x, y, 48.0f, 505.0f, 300.0f, 75.0f)) {
            beginDrag(kParameterCorrection, x, 72.0f, 335.0f);
            return true;
        }
        if (inside(x, y, 355.0f, 505.0f, 285.0f, 75.0f)) {
            beginDrag(kParameterRetune, x, 370.0f, 630.0f);
            return true;
        }
        if (inside(x, y, 650.0f, 505.0f, 302.0f, 75.0f)) {
            beginDrag(kParameterHumanize, x, 665.0f, 930.0f);
            return true;
        }
        return false;
    }

    bool onMotion(const MotionEvent& event) override
    {
        if (draggingParameter_ < 0)
            return false;
        const float x = static_cast<float>(event.pos.getX()) * designWidth / getWidth();
        if (draggingParameter_ == kParameterCorrection)
            setDraggedValue(x, 72.0f, 335.0f);
        else if (draggingParameter_ == kParameterRetune)
            setDraggedValue(x, 370.0f, 630.0f);
        else
            setDraggedValue(x, 665.0f, 930.0f);
        return true;
    }

private:
    static constexpr float designWidth = 1000.0f;
    static constexpr float designHeight = 620.0f;
    static constexpr std::array<const char*, 12> noteNames{{
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    }};
    static constexpr std::array<const char*, 3> scaleNames{{"Chromatic", "Major", "Minor"}};

    static bool inside(const float x, const float y, const float left, const float top,
                       const float width, const float height) noexcept
    {
        return x >= left && x <= left + width && y >= top && y <= top + height;
    }

    void drawText(const float x, const float y, const float size,
                  const char* text, const int red, const int green, const int blue)
    {
        fontFace("sans");
        fontSize(size);
        textAlign(ALIGN_LEFT | ALIGN_TOP);
        fillColor(red, green, blue);
        this->text(x, y, text, nullptr);
    }

    void drawPanel(const float x, const float y, const float width, const float height)
    {
        beginPath();
        roundedRect(x, y, width, height, 16.0f);
        fillColor(17, 25, 38);
        fill();
        strokeColor(39, 54, 72);
        strokeWidth(1.0f);
        stroke();
    }

    void drawHeader()
    {
        drawText(40.0f, 22.0f, 18.0f, "MIX XAUR", 92, 224, 211);
        drawText(40.0f, 48.0f, 27.0f, "AutoTune", 240, 245, 249);
        drawText(222.0f, 56.0f, 12.0f, "REAL-TIME VOCAL PITCH CORRECTION", 133, 151, 174);

        beginPath();
        roundedRect(850.0f, 16.0f, 100.0f, 38.0f, 10.0f);
        fillColor(parameters_[kParameterBypass] >= 0.5f ? 145 : 26,
                  parameters_[kParameterBypass] >= 0.5f ? 51 : 38,
                  parameters_[kParameterBypass] >= 0.5f ? 58 : 52);
        fill();
        drawText(875.0f, 27.0f, 12.0f,
                 parameters_[kParameterBypass] >= 0.5f ? "BYPASSED" : "ACTIVE",
                 242, 247, 250);

    }

    void drawPitchMonitor()
    {
        drawPanel(40.0f, 88.0f, 920.0f, 330.0f);
        drawText(68.0f, 111.0f, 12.0f, "LIVE PITCH MONITOR", 135, 155, 179);

        const float confidence = std::clamp(parameters_[kParameterConfidenceMeter], 0.0f, 1.0f);
        beginPath();
        roundedRect(790.0f, 111.0f, 140.0f, 7.0f, 4.0f);
        fillColor(34, 48, 65);
        fill();
        beginPath();
        roundedRect(790.0f, 111.0f, 140.0f * confidence, 7.0f, 4.0f);
        fillColor(92, 224, 211);
        fill();
        drawText(790.0f, 126.0f, 10.0f, "DETECTION CONFIDENCE", 119, 139, 158);

        const bool hasPitch = confidence > 0.15f;
        char noteLabel[24] = "--";
        char centsLabel[32] = "Waiting for voice";
        float cents = parameters_[kParameterCentsMeter];
        if (hasPitch) {
            const int target = std::clamp(
                static_cast<int>(std::lround(parameters_[kParameterPitchMeter])), 0, 127);
            const int octave = target / 12 - 1;
            std::snprintf(noteLabel, sizeof(noteLabel), "%s%d", noteNames[target % 12], octave);
            std::snprintf(centsLabel, sizeof(centsLabel), "%+.0f cents", cents);
        }

        drawText(80.0f, 179.0f, 72.0f, noteLabel, hasPitch ? 242 : 88,
                 hasPitch ? 247 : 107, hasPitch ? 250 : 129);
        drawText(86.0f, 267.0f, 15.0f, "TARGET NOTE", 125, 146, 170);
        drawText(86.0f, 296.0f, 18.0f, centsLabel, 92, 224, 211);

        constexpr float gaugeLeft = 365.0f;
        constexpr float gaugeRight = 920.0f;
        constexpr float gaugeCenter = (gaugeLeft + gaugeRight) * 0.5f;
        constexpr float gaugeY = 250.0f;
        beginPath();
        roundedRect(gaugeLeft, gaugeY - 5.0f, gaugeRight - gaugeLeft, 10.0f, 5.0f);
        fillColor(36, 49, 66);
        fill();

        for (int tick = -50; tick <= 50; tick += 10) {
            const float x = gaugeCenter + static_cast<float>(tick) * 5.0f;
            beginPath();
            moveTo(x, gaugeY - (tick == 0 ? 20.0f : 10.0f));
            lineTo(x, gaugeY + (tick == 0 ? 20.0f : 10.0f));
            strokeColor(tick == 0 ? 92 : 73, tick == 0 ? 224 : 91, tick == 0 ? 211 : 112);
            strokeWidth(tick == 0 ? 2.0f : 1.0f);
            stroke();
        }

        if (hasPitch) {
            const float markerX = gaugeCenter + std::clamp(cents, -50.0f, 50.0f) * 5.0f;
            beginPath();
            circle(markerX, gaugeY, 11.0f);
            fillColor(92, 224, 211);
            fill();
            beginPath();
            circle(markerX, gaugeY, 5.0f);
            fillColor(11, 20, 31);
            fill();
        }

        drawText(gaugeLeft, 286.0f, 11.0f, "-50", 113, 132, 154);
        drawText(gaugeCenter - 8.0f, 286.0f, 11.0f, "0", 145, 164, 185);
        drawText(gaugeRight - 28.0f, 286.0f, 11.0f, "+50", 113, 132, 154);
        drawText(gaugeLeft, 321.0f, 11.0f, "FLAT", 113, 132, 154);
        drawText(gaugeRight - 37.0f, 321.0f, 11.0f, "SHARP", 113, 132, 154);

        drawText(68.0f, 374.0f, 11.0f,
                 "Monophonic voice tracking  |  60 ms processing latency",
                 107, 126, 149);
    }

    void drawSlider(const float left, const float right, const float y,
                    const float normalized, const char* title, const char* value)
    {
        drawText(left, y - 51.0f, 12.0f, title, 143, 162, 184);
        drawText(right - 86.0f, y - 51.0f, 12.0f, value, 92, 224, 211);
        beginPath();
        roundedRect(left, y, right - left, 8.0f, 4.0f);
        fillColor(38, 51, 68);
        fill();
        beginPath();
        roundedRect(left, y, (right - left) * std::clamp(normalized, 0.0f, 1.0f),
                    8.0f, 4.0f);
        fillColor(92, 224, 211);
        fill();
        const float knobX = left + (right - left) * std::clamp(normalized, 0.0f, 1.0f);
        beginPath();
        circle(knobX, y + 4.0f, 10.0f);
        fillColor(235, 248, 248);
        fill();
        beginPath();
        circle(knobX, y + 4.0f, 5.0f);
        fillColor(92, 224, 211);
        fill();
    }

    void drawControls()
    {
        drawPanel(40.0f, 438.0f, 920.0f, 142.0f);

        const int key = std::clamp(
            static_cast<int>(std::lround(parameters_[kParameterKey])), 0, 11);
        const int scaleValue = std::clamp(
            static_cast<int>(std::lround(parameters_[kParameterScale])), 0, 2);
        beginPath();
        roundedRect(68.0f, 454.0f, 150.0f, 48.0f, 10.0f);
        fillColor(23, 33, 48);
        fill();
        beginPath();
        roundedRect(245.0f, 454.0f, 170.0f, 48.0f, 10.0f);
        fillColor(23, 33, 48);
        fill();
        drawText(82.0f, 460.0f, 9.0f, "KEY", 123, 143, 165);
        drawText(82.0f, 478.0f, 16.0f, noteNames[key], 240, 245, 249);
        drawText(259.0f, 460.0f, 9.0f, "SCALE", 123, 143, 165);
        drawText(259.0f, 478.0f, 16.0f, scaleNames[scaleValue], 240, 245, 249);

        char correctionLabel[24];
        std::snprintf(correctionLabel, sizeof(correctionLabel), "%.0f%%",
                      parameters_[kParameterCorrection]);
        drawSlider(72.0f, 335.0f, 560.0f, parameters_[kParameterCorrection] / 100.0f,
                   "CORRECTION AMOUNT", correctionLabel);

        const float retune = std::clamp(parameters_[kParameterRetune], 5.0f, 200.0f);
        const float retuneNormalized =
            std::log(retune / 5.0f) / std::log(200.0f / 5.0f);
        char retuneLabel[24];
        std::snprintf(retuneLabel, sizeof(retuneLabel), "%.0f ms", retune);
        drawSlider(370.0f, 630.0f, 560.0f, retuneNormalized,
                   "RETUNE SPEED", retuneLabel);

        char humanizeLabel[24];
        std::snprintf(humanizeLabel, sizeof(humanizeLabel), "%.0f%%",
                      parameters_[kParameterHumanize]);
        drawSlider(665.0f, 930.0f, 560.0f, parameters_[kParameterHumanize] / 100.0f,
                   "HUMANIZE", humanizeLabel);
    }

    void beginDrag(const uint32_t parameter, const float x, const float left, const float right)
    {
        draggingParameter_ = static_cast<int>(parameter);
        editParameter(parameter, true);
        setDraggedValue(x, left, right);
    }

    void setDraggedValue(const float x, const float left, const float right)
    {
        const float normalized = std::clamp((x - left) / (right - left), 0.0f, 1.0f);
        if (draggingParameter_ == kParameterCorrection)
            changeParameter(kParameterCorrection, normalized * 100.0f);
        else if (draggingParameter_ == kParameterRetune)
            changeParameter(kParameterRetune, 5.0f * std::pow(40.0f, normalized));
        else
            changeParameter(kParameterHumanize, normalized * 100.0f);
    }

    void changeParameter(const uint32_t parameter, const float value)
    {
        parameters_[parameter] = value;
        setParameterValue(parameter, value);
        repaint();
    }

    std::array<float, kParameterCount> parameters_{};
    int draggingParameter_ = -1;
};

UI* createUI()
{
    return new MixXaurAutoTuneUI();
}

END_NAMESPACE_DISTRHO
