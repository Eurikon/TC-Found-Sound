#pragma once
#include <rack.hpp>

using namespace rack;

struct TCLogoWidget : Widget {
    enum Style {
        COMPACT,
        FULL,
        WIDE,
        SMALL
    };

    Style style;
    Module* module;

    explicit TCLogoWidget(Style s = FULL, Module* m = nullptr) : style(s), module(m) {
        if (style == COMPACT) {
            box.size = Vec(20, 30);
        } else if (style == WIDE) {
            box.size = Vec(100, 12);
        } else if (style == SMALL) {
            box.size = Vec(40, 12);
        } else {
            box.size = Vec(42, 20);
        }
    }

    void draw(const DrawArgs& args) override {
        std::shared_ptr<Font> sonoFont = APP->window->loadFont(asset::plugin(pluginInstance, "res/fonts/Sono/static/Sono-Bold.ttf"));
        if (!sonoFont) return;

        nvgFontFaceId(args.vg, sonoFont->handle);
        nvgFontSize(args.vg, 12.0f);
        nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);

        if (style == COMPACT) {
            drawCompact(args);
        } else if (style == WIDE) {
            drawWide(args);
        } else if (style == SMALL) {
            drawSmall(args);
        } else {
            drawFull(args);
        }
    }

private:
    void drawCompact(const DrawArgs& args) {

        nvgFillColor(args.vg, nvgRGB(0xff, 0xc0, 0x50));
        for (int dx = -1; dx <= 1; dx++) {
            for (int dy = -1; dy <= 1; dy++) {
                if (dx != 0 || dy != 0) {
                    nvgText(args.vg, dx * 0.3f, -4 + dy * 0.3f, "T", NULL);
                }
            }
        }
        nvgFillColor(args.vg, nvgRGB(0x2d, 0x2d, 0x2d));
        nvgText(args.vg, 0, -4, "T", NULL);

        nvgFillColor(args.vg, nvgRGB(0xff, 0xc0, 0x50));
        for (int dx = -1; dx <= 1; dx++) {
            for (int dy = -1; dy <= 1; dy++) {
                if (dx != 0 || dy != 0) {
                    nvgText(args.vg, dx * 0.3f, 4 + dy * 0.3f, "C", NULL);
                }
            }
        }
        nvgFillColor(args.vg, nvgRGB(0x2d, 0x2d, 0x2d));
        nvgText(args.vg, 0, 4, "C", NULL);

        nvgFillColor(args.vg, nvgRGB(0xff, 0xff, 0xff));
        for (int dx = -1; dx <= 1; dx++) {
            for (int dy = -1; dy <= 1; dy++) {
                if (dx != 0 || dy != 0) {
                    nvgText(args.vg, dx * 0.3f, 12 + dy * 0.3f, "∞", NULL);
                }
            }
        }
        nvgFillColor(args.vg, nvgRGB(0x2d, 0x2d, 0x2d));
        nvgText(args.vg, 0, 12, "∞", NULL);
    }

    void drawFull(const DrawArgs& args) {

        nvgFillColor(args.vg, nvgRGB(0xff, 0xc0, 0x50));
        for (int dx = -1; dx <= 1; dx++) {
            for (int dy = -1; dy <= 1; dy++) {
                if (dx != 0 || dy != 0) {
                    nvgText(args.vg, -15 + dx * 0.3f, dy * 0.3f, "T", NULL);
                }
            }
        }
        nvgFillColor(args.vg, nvgRGB(0x2d, 0x2d, 0x2d));
        nvgText(args.vg, -15, 0, "T", NULL);

        nvgFillColor(args.vg, nvgRGB(0xff, 0xff, 0xff));
        for (int dx = -1; dx <= 1; dx++) {
            for (int dy = -1; dy <= 1; dy++) {
                if (dx != 0 || dy != 0) {
                    nvgText(args.vg, 7 + dx * 0.3f, dy * 0.3f, "WISTED", NULL);
                }
            }
        }
        nvgFillColor(args.vg, nvgRGB(0x2d, 0x2d, 0x2d));
        nvgText(args.vg, 7, 0, "WISTED", NULL);

        nvgFillColor(args.vg, nvgRGB(0xff, 0xc0, 0x50));
        for (int dx = -1; dx <= 1; dx++) {
            for (int dy = -1; dy <= 1; dy++) {
                if (dx != 0 || dy != 0) {
                    nvgText(args.vg, -15 + dx * 0.3f, 10 + dy * 0.3f, "C", NULL);
                }
            }
        }
        nvgFillColor(args.vg, nvgRGB(0x2d, 0x2d, 0x2d));
        nvgText(args.vg, -15, 10, "C", NULL);

        nvgFillColor(args.vg, nvgRGB(0xff, 0xff, 0xff));
        for (int dx = -1; dx <= 1; dx++) {
            for (int dy = -1; dy <= 1; dy++) {
                if (dx != 0 || dy != 0) {
                    nvgText(args.vg, 1 + dx * 0.3f, 10 + dy * 0.3f, "ABLE", NULL);
                }
            }
        }
        nvgFillColor(args.vg, nvgRGB(0x2d, 0x2d, 0x2d));
        nvgText(args.vg, 1, 10, "ABLE", NULL);

        nvgFillColor(args.vg, nvgRGB(0xff, 0xff, 0xff));
        for (int dx = -1; dx <= 1; dx++) {
            for (int dy = -1; dy <= 1; dy++) {
                if (dx != 0 || dy != 0) {
                    nvgText(args.vg, 20 + dx * 0.3f, 10 + dy * 0.3f, "∞", NULL);
                }
            }
        }
        nvgFillColor(args.vg, nvgRGB(0x2d, 0x2d, 0x2d));
        nvgText(args.vg, 20, 10, "∞", NULL);
    }

    void drawWide(const DrawArgs& args) {

        float cx = 50.f;
        float cy = 6.f;

        float gap = 8.f;

        nvgTextAlign(args.vg, NVG_ALIGN_RIGHT | NVG_ALIGN_MIDDLE);

        nvgFillColor(args.vg, nvgRGB(0xff, 0xff, 0xff));
        for (int dx = -1; dx <= 1; dx++) {
            for (int dy = -1; dy <= 1; dy++) {
                if (dx != 0 || dy != 0) {
                    nvgText(args.vg, cx - gap + dx * 0.3f, cy + dy * 0.3f, "WISTED", NULL);
                }
            }
        }
        nvgFillColor(args.vg, nvgRGB(0x2d, 0x2d, 0x2d));
        nvgText(args.vg, cx - gap, cy, "WISTED", NULL);

        float wistedWidth = nvgTextBounds(args.vg, 0, 0, "WISTED", NULL, NULL);
        float tPos = cx - gap - wistedWidth;

        nvgFillColor(args.vg, nvgRGB(0xff, 0xc0, 0x50));
        for (int dx = -1; dx <= 1; dx++) {
            for (int dy = -1; dy <= 1; dy++) {
                if (dx != 0 || dy != 0) {
                    nvgText(args.vg, tPos + dx * 0.3f, cy + dy * 0.3f, "T", NULL);
                }
            }
        }
        nvgFillColor(args.vg, nvgRGB(0x2d, 0x2d, 0x2d));
        nvgText(args.vg, tPos, cy, "T", NULL);

        nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
        nvgFillColor(args.vg, nvgRGB(0xff, 0xff, 0xff));
        for (int dx = -1; dx <= 1; dx++) {
            for (int dy = -1; dy <= 1; dy++) {
                if (dx != 0 || dy != 0) {
                    nvgText(args.vg, cx + dx * 0.3f, cy + dy * 0.3f, "∞", NULL);
                }
            }
        }
        nvgFillColor(args.vg, nvgRGB(0x2d, 0x2d, 0x2d));
        nvgText(args.vg, cx, cy, "∞", NULL);

        nvgTextAlign(args.vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);

        nvgFillColor(args.vg, nvgRGB(0xff, 0xc0, 0x50));
        for (int dx = -1; dx <= 1; dx++) {
            for (int dy = -1; dy <= 1; dy++) {
                if (dx != 0 || dy != 0) {
                    nvgText(args.vg, cx + gap + dx * 0.3f, cy + dy * 0.3f, "C", NULL);
                }
            }
        }
        nvgFillColor(args.vg, nvgRGB(0x2d, 0x2d, 0x2d));
        nvgText(args.vg, cx + gap, cy, "C", NULL);

        float cWidth = nvgTextBounds(args.vg, 0, 0, "C", NULL, NULL);
        float ablePos = cx + gap + cWidth;

        nvgFillColor(args.vg, nvgRGB(0xff, 0xff, 0xff));
        for (int dx = -1; dx <= 1; dx++) {
            for (int dy = -1; dy <= 1; dy++) {
                if (dx != 0 || dy != 0) {
                    nvgText(args.vg, ablePos + dx * 0.3f, cy + dy * 0.3f, "ABLE", NULL);
                }
            }
        }
        nvgFillColor(args.vg, nvgRGB(0x2d, 0x2d, 0x2d));
        nvgText(args.vg, ablePos, cy, "ABLE", NULL);

        nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
    }

    void drawSmall(const DrawArgs& args) {
        float cy = 6.f;

        nvgFillColor(args.vg, nvgRGB(0xff, 0xc0, 0x50));
        for (int dx = -1; dx <= 1; dx++)
            for (int dy = -1; dy <= 1; dy++)
                if (dx != 0 || dy != 0)
                    nvgText(args.vg, -8 + dx * 0.3f, cy + dy * 0.3f, "T", NULL);
        nvgFillColor(args.vg, nvgRGB(0x2d, 0x2d, 0x2d));
        nvgText(args.vg, -8, cy, "T", NULL);

        nvgFillColor(args.vg, nvgRGB(0xff, 0xc0, 0x50));
        for (int dx = -1; dx <= 1; dx++)
            for (int dy = -1; dy <= 1; dy++)
                if (dx != 0 || dy != 0)
                    nvgText(args.vg, 0 + dx * 0.3f, cy + dy * 0.3f, "C", NULL);
        nvgFillColor(args.vg, nvgRGB(0x2d, 0x2d, 0x2d));
        nvgText(args.vg, 0, cy, "C", NULL);

        nvgFillColor(args.vg, nvgRGB(0xff, 0xff, 0xff));
        for (int dx = -1; dx <= 1; dx++)
            for (int dy = -1; dy <= 1; dy++)
                if (dx != 0 || dy != 0)
                    nvgText(args.vg, 10 + dx * 0.3f, cy + dy * 0.3f, "∞", NULL);
        nvgFillColor(args.vg, nvgRGB(0x2d, 0x2d, 0x2d));
        nvgText(args.vg, 10, cy, "∞", NULL);
    }
};
