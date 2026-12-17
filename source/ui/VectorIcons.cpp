#include "VectorIcons.hpp"

#include <algorithm>
#include <cmath>

namespace ui {

namespace {

constexpr float kPi = 3.14159265f;

void drawConsoleIcon(NVGcontext* vg, const std::string& id) {
    if (id == "nes") {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -18.0f, -10.0f, 36.0f, 20.0f, 2.5f);
        nvgFillColor(vg, nvgRGBA(30, 32, 36, 255));
        nvgFill(vg);
        nvgStrokeColor(vg, nvgRGBA(220, 30, 30, 240));
        nvgStrokeWidth(vg, 1.3f);
        nvgStroke(vg);

        nvgBeginPath(vg);
        nvgRect(vg, -14.0f, -2.5f, 9.0f, 5.0f);
        nvgRect(vg, -12.0f, -4.5f, 5.0f, 9.0f);
        nvgFillColor(vg, nvgRGBA(180, 185, 195, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, -2.5f, 1.5f, 2.2f, 4.0f, 1.0f);
        nvgRoundedRect(vg, 0.8f, 1.5f, 2.2f, 4.0f, 1.0f);
        nvgFillColor(vg, nvgRGBA(130, 135, 145, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgCircle(vg, 7.5f, 2.0f, 2.4f);
        nvgCircle(vg, 13.0f, 2.0f, 2.4f);
        nvgFillColor(vg, nvgRGBA(235, 30, 35, 255));
        nvgFill(vg);
    } else if (id == "snes") {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -18.0f, -9.0f, 36.0f, 18.0f, 8.5f);
        nvgFillColor(vg, nvgRGBA(185, 190, 205, 255));
        nvgFill(vg);
        nvgStrokeColor(vg, nvgRGBA(124, 77, 255, 240));
        nvgStrokeWidth(vg, 1.2f);
        nvgStroke(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, -15.0f, -7.0f, 30.0f, 14.0f, 6.5f);
        nvgFillColor(vg, nvgRGBA(140, 145, 160, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRect(vg, -12.0f, -2.0f, 8.0f, 4.0f);
        nvgRect(vg, -10.0f, -4.0f, 4.0f, 8.0f);
        nvgFillColor(vg, nvgRGBA(35, 38, 45, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgCircle(vg, 10.0f, -3.5f, 2.0f);
        nvgFillColor(vg, nvgRGBA(33, 150, 243, 255));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, 13.5f, 0.0f, 2.0f);
        nvgFillColor(vg, nvgRGBA(244, 67, 54, 255));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, 10.0f, 3.5f, 2.0f);
        nvgFillColor(vg, nvgRGBA(255, 214, 0, 255));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, 6.5f, 0.0f, 2.0f);
        nvgFillColor(vg, nvgRGBA(76, 175, 80, 255));
        nvgFill(vg);
    } else if (id == "n64") {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -17.0f, -11.0f, 34.0f, 10.0f, 3.5f);
        nvgRoundedRect(vg, -15.5f, -3.0f, 7.5f, 14.0f, 3.2f);
        nvgRoundedRect(vg, 8.0f, -3.0f, 7.5f, 14.0f, 3.2f);
        nvgRoundedRect(vg, -4.0f, -3.0f, 8.0f, 16.0f, 3.2f);
        nvgFillColor(vg, nvgRGBA(0, 160, 75, 235));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgCircle(vg, 0.0f, -4.0f, 3.5f);
        nvgFillColor(vg, nvgRGBA(220, 225, 235, 255));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, 0.0f, -4.0f, 1.8f);
        nvgFillColor(vg, nvgRGBA(50, 55, 65, 255));
        nvgFill(vg);
    } else if (id == "gbc") {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -11.0f, -16.0f, 22.0f, 32.0f, 3.5f);
        nvgFillColor(vg, nvgRGBA(156, 39, 176, 230));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, -8.5f, -13.5f, 17.0f, 13.5f, 2.0f);
        nvgFillColor(vg, nvgRGBA(40, 45, 55, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, -6.0f, -11.5f, 12.0f, 9.5f, 1.0f);
        nvgFillColor(vg, nvgRGBA(139, 172, 15, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRect(vg, -7.0f, 3.0f, 5.0f, 2.2f);
        nvgRect(vg, -5.6f, 1.6f, 2.2f, 5.0f);
        nvgFillColor(vg, nvgRGBA(30, 32, 40, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgCircle(vg, 3.0f, 5.0f, 1.6f);
        nvgCircle(vg, 6.2f, 3.0f, 1.6f);
        nvgFillColor(vg, nvgRGBA(220, 35, 55, 255));
        nvgFill(vg);
    } else if (id == "gba") {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -18.0f, -11.0f, 36.0f, 22.0f, 7.0f);
        nvgFillColor(vg, nvgRGBA(63, 81, 181, 235));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, -9.0f, -7.0f, 18.0f, 14.0f, 2.0f);
        nvgFillColor(vg, nvgRGBA(20, 25, 38, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, -7.5f, -5.5f, 15.0f, 11.0f, 1.0f);
        nvgFillColor(vg, nvgRGBA(60, 110, 175, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRect(vg, -15.0f, -1.0f, 4.5f, 2.0f);
        nvgRect(vg, -13.8f, -2.2f, 2.0f, 4.5f);
        nvgFillColor(vg, nvgRGBA(180, 185, 195, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgCircle(vg, 12.0f, 1.2f, 1.6f);
        nvgCircle(vg, 14.5f, -1.5f, 1.6f);
        nvgFillColor(vg, nvgRGBA(200, 205, 215, 255));
        nvgFill(vg);
    } else if (id == "nds") {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -13.0f, -15.0f, 26.0f, 13.0f, 2.5f);
        nvgFillColor(vg, nvgRGBA(0, 188, 212, 230));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -7.5f, -13.0f, 15.0f, 9.0f, 1.5f);
        nvgFillColor(vg, nvgRGBA(25, 30, 42, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, -10.0f, -1.5f, 20.0f, 3.0f, 1.0f);
        nvgFillColor(vg, nvgRGBA(15, 20, 30, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, -13.0f, 2.0f, 26.0f, 13.0f, 2.5f);
        nvgFillColor(vg, nvgRGBA(0, 188, 212, 230));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -7.5f, 4.0f, 15.0f, 9.0f, 1.5f);
        nvgFillColor(vg, nvgRGBA(30, 50, 70, 255));
        nvgFill(vg);
    } else if (id == "3ds") {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -15.0f, -15.0f, 30.0f, 13.0f, 2.5f);
        nvgFillColor(vg, nvgRGBA(244, 67, 54, 230));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -11.0f, -13.0f, 22.0f, 9.0f, 1.5f);
        nvgFillColor(vg, nvgRGBA(20, 25, 35, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, -12.0f, -1.5f, 24.0f, 3.0f, 1.0f);
        nvgFillColor(vg, nvgRGBA(15, 20, 28, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, -15.0f, 2.0f, 30.0f, 13.0f, 2.5f);
        nvgFillColor(vg, nvgRGBA(244, 67, 54, 230));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -7.5f, 4.0f, 15.0f, 9.0f, 1.5f);
        nvgFillColor(vg, nvgRGBA(45, 55, 75, 255));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, -11.5f, 7.0f, 2.2f);
        nvgFillColor(vg, nvgRGBA(190, 195, 205, 255));
        nvgFill(vg);
    } else if (id == "gamecube") {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -9.0f, -15.0f, 18.0f, 8.0f, 3.0f);
        nvgStrokeColor(vg, nvgRGBA(103, 58, 183, 255));
        nvgStrokeWidth(vg, 2.4f);
        nvgStroke(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, -14.0f, -8.0f, 28.0f, 22.0f, 4.0f);
        nvgFillColor(vg, nvgRGBA(103, 58, 183, 235));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgCircle(vg, 0.0f, -2.0f, 6.5f);
        nvgFillColor(vg, nvgRGBA(30, 20, 50, 255));
        nvgFill(vg);

        for (int i = 0; i < 4; ++i) {
            nvgBeginPath(vg);
            nvgCircle(vg, -7.5f + i * 5.0f, 7.5f, 1.5f);
            nvgFillColor(vg, nvgRGBA(20, 15, 35, 255));
            nvgFill(vg);
        }
    } else if (id == "wii") {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -6.5f, -17.0f, 13.0f, 34.0f, 3.5f);
        nvgFillColor(vg, nvgRGBA(235, 240, 250, 255));
        nvgFill(vg);
        nvgStrokeColor(vg, nvgRGBA(33, 150, 243, 220));
        nvgStrokeWidth(vg, 1.2f);
        nvgStroke(vg);

        nvgBeginPath(vg);
        nvgRect(vg, -3.5f, -13.5f, 7.0f, 2.4f);
        nvgRect(vg, -1.2f, -15.8f, 2.4f, 7.0f);
        nvgFillColor(vg, nvgRGBA(150, 160, 175, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgCircle(vg, 0.0f, -4.5f, 3.2f);
        nvgFillColor(vg, nvgRGBA(180, 205, 235, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgCircle(vg, -3.0f, 2.5f, 1.0f);
        nvgCircle(vg, 0.0f, 2.5f, 1.2f);
        nvgCircle(vg, 3.0f, 2.5f, 1.0f);
        nvgFillColor(vg, nvgRGBA(33, 150, 243, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgCircle(vg, 0.0f, 7.5f, 1.5f);
        nvgCircle(vg, 0.0f, 11.5f, 1.5f);
        nvgFillColor(vg, nvgRGBA(160, 170, 185, 255));
        nvgFill(vg);
    } else if (id == "wiiu") {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -18.0f, -11.5f, 36.0f, 23.0f, 6.0f);
        nvgFillColor(vg, nvgRGBA(0, 172, 237, 235));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, -10.0f, -7.5f, 20.0f, 15.0f, 2.0f);
        nvgFillColor(vg, nvgRGBA(20, 30, 45, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgCircle(vg, -14.0f, -5.5f, 2.6f);
        nvgCircle(vg, 14.0f, -5.5f, 2.6f);
        nvgFillColor(vg, nvgRGBA(220, 230, 240, 255));
        nvgFill(vg);
    } else if (id == "ps1") {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -17.0f, -9.0f, 34.0f, 12.0f, 4.0f);
        nvgRoundedRect(vg, -16.5f, -1.0f, 8.5f, 14.0f, 3.5f);
        nvgRoundedRect(vg, 8.0f, -1.0f, 8.5f, 14.0f, 3.5f);
        nvgFillColor(vg, nvgRGBA(165, 170, 185, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgCircle(vg, 12.0f, -6.0f, 1.6f);
        nvgFillColor(vg, nvgRGBA(0, 230, 150, 255));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, 14.5f, -3.5f, 1.6f);
        nvgFillColor(vg, nvgRGBA(245, 60, 60, 255));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, 12.0f, -1.0f, 1.6f);
        nvgFillColor(vg, nvgRGBA(60, 130, 245, 255));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, 9.5f, -3.5f, 1.6f);
        nvgFillColor(vg, nvgRGBA(245, 120, 180, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgCircle(vg, -12.0f, -6.0f, 1.4f);
        nvgCircle(vg, -9.5f, -3.5f, 1.4f);
        nvgCircle(vg, -12.0f, -1.0f, 1.4f);
        nvgCircle(vg, -14.5f, -3.5f, 1.4f);
        nvgFillColor(vg, nvgRGBA(40, 45, 55, 255));
        nvgFill(vg);
    } else if (id == "ps2") {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -17.0f, -9.0f, 34.0f, 12.0f, 4.0f);
        nvgRoundedRect(vg, -16.5f, -1.0f, 8.5f, 14.0f, 3.5f);
        nvgRoundedRect(vg, 8.0f, -1.0f, 8.5f, 14.0f, 3.5f);
        nvgFillColor(vg, nvgRGBA(35, 38, 45, 255));
        nvgFill(vg);
        nvgStrokeColor(vg, nvgRGBA(0, 100, 220, 240));
        nvgStrokeWidth(vg, 1.1f);
        nvgStroke(vg);

        nvgBeginPath(vg);
        nvgCircle(vg, -5.0f, 4.0f, 3.5f);
        nvgCircle(vg, 5.0f, 4.0f, 3.5f);
        nvgFillColor(vg, nvgRGBA(20, 22, 28, 255));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, -5.0f, 4.0f, 2.0f);
        nvgCircle(vg, 5.0f, 4.0f, 2.0f);
        nvgFillColor(vg, nvgRGBA(60, 65, 75, 255));
        nvgFill(vg);
    } else if (id == "psp") {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -18.0f, -10.0f, 36.0f, 20.0f, 7.0f);
        nvgFillColor(vg, nvgRGBA(25, 28, 35, 255));
        nvgFill(vg);
        nvgStrokeColor(vg, nvgRGBA(30, 136, 229, 240));
        nvgStrokeWidth(vg, 1.1f);
        nvgStroke(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, -10.5f, -7.0f, 21.0f, 14.0f, 2.0f);
        nvgFillColor(vg, nvgRGBA(15, 55, 95, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgCircle(vg, -14.5f, -2.5f, 2.2f);
        nvgCircle(vg, -14.5f, 4.5f, 1.8f);
        nvgCircle(vg, 14.5f, -2.5f, 2.2f);
        nvgFillColor(vg, nvgRGBA(140, 150, 165, 255));
        nvgFill(vg);
    } else if (id == "psvita") {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -18.0f, -10.0f, 36.0f, 20.0f, 8.5f);
        nvgFillColor(vg, nvgRGBA(0, 150, 214, 235));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, -10.5f, -7.0f, 21.0f, 14.0f, 2.0f);
        nvgFillColor(vg, nvgRGBA(15, 25, 38, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgCircle(vg, -14.5f, 1.0f, 2.4f);
        nvgCircle(vg, 14.5f, 1.0f, 2.4f);
        nvgFillColor(vg, nvgRGBA(220, 230, 245, 255));
        nvgFill(vg);
    } else if (id == "sega_ms") {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -17.0f, -9.0f, 34.0f, 18.0f, 2.0f);
        nvgFillColor(vg, nvgRGBA(28, 30, 35, 255));
        nvgFill(vg);
        nvgStrokeColor(vg, nvgRGBA(233, 30, 99, 230));
        nvgStrokeWidth(vg, 1.2f);
        nvgStroke(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, -13.0f, -4.5f, 9.0f, 9.0f, 1.5f);
        nvgFillColor(vg, nvgRGBA(55, 60, 70, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, 4.5f, -3.5f, 4.0f, 7.0f, 1.0f);
        nvgRoundedRect(vg, 9.5f, -3.5f, 4.0f, 7.0f, 1.0f);
        nvgFillColor(vg, nvgRGBA(233, 30, 99, 255));
        nvgFill(vg);
    } else if (id == "sega_gg") {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -17.0f, -10.5f, 34.0f, 21.0f, 5.0f);
        nvgFillColor(vg, nvgRGBA(30, 35, 42, 255));
        nvgFill(vg);
        nvgStrokeColor(vg, nvgRGBA(0, 150, 136, 230));
        nvgStrokeWidth(vg, 1.2f);
        nvgStroke(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, -8.0f, -6.5f, 16.0f, 13.0f, 2.0f);
        nvgFillColor(vg, nvgRGBA(30, 65, 80, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRect(vg, 11.5f, -5.0f, 2.5f, 1.5f);
        nvgFillColor(vg, nvgRGBA(233, 30, 99, 255));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgRect(vg, 11.5f, -2.5f, 2.5f, 1.5f);
        nvgFillColor(vg, nvgRGBA(255, 193, 7, 255));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgRect(vg, 11.5f, 0.0f, 2.5f, 1.5f);
        nvgFillColor(vg, nvgRGBA(33, 150, 243, 255));
        nvgFill(vg);
    } else if (id == "sega_md") {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -18.0f, -9.5f, 36.0f, 19.0f, 7.5f);
        nvgFillColor(vg, nvgRGBA(35, 38, 44, 255));
        nvgFill(vg);
        nvgStrokeColor(vg, nvgRGBA(140, 150, 165, 200));
        nvgStrokeWidth(vg, 1.2f);
        nvgStroke(vg);

        nvgBeginPath(vg);
        nvgCircle(vg, -10.5f, 0.0f, 5.0f);
        nvgFillColor(vg, nvgRGBA(55, 60, 70, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgCircle(vg, 5.0f, 2.5f, 2.0f);
        nvgCircle(vg, 9.5f, 0.0f, 2.0f);
        nvgCircle(vg, 14.0f, -2.5f, 2.0f);
        nvgFillColor(vg, nvgRGBA(180, 185, 200, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, -1.5f, -5.0f, 3.0f, 2.0f, 1.0f);
        nvgFillColor(vg, nvgRGBA(230, 30, 40, 255));
        nvgFill(vg);
    } else if (id == "sega_cd") {
        nvgBeginPath(vg);
        nvgCircle(vg, 0.0f, 0.0f, 14.0f);
        nvgFillColor(vg, nvgRGBA(195, 205, 215, 240));
        nvgFill(vg);
        nvgStrokeColor(vg, nvgRGBA(76, 175, 80, 240));
        nvgStrokeWidth(vg, 1.4f);
        nvgStroke(vg);

        nvgBeginPath(vg);
        nvgCircle(vg, 0.0f, 0.0f, 5.5f);
        nvgFillColor(vg, nvgRGBA(140, 150, 165, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgCircle(vg, 0.0f, 0.0f, 2.8f);
        nvgFillColor(vg, nvgRGBA(25, 30, 40, 255));
        nvgFill(vg);
    } else if (id == "sega_32x") {
        nvgBeginPath(vg);
        nvgMoveTo(vg, -15.0f, 9.0f);
        nvgLineTo(vg, -11.0f, -9.0f);
        nvgLineTo(vg, 11.0f, -9.0f);
        nvgLineTo(vg, 15.0f, 9.0f);
        nvgClosePath(vg);
        nvgFillColor(vg, nvgRGBA(255, 152, 0, 230));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, -8.0f, -4.0f, 16.0f, 8.0f, 2.0f);
        nvgFillColor(vg, nvgRGBA(30, 35, 42, 255));
        nvgFill(vg);
    } else if (id == "dreamcast") {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -16.0f, -11.0f, 32.0f, 22.0f, 6.5f);
        nvgFillColor(vg, nvgRGBA(235, 240, 250, 255));
        nvgFill(vg);
        nvgStrokeColor(vg, nvgRGBA(255, 87, 34, 230));
        nvgStrokeWidth(vg, 1.4f);
        nvgStroke(vg);

        nvgBeginPath(vg);
        nvgRoundedRect(vg, -5.5f, -9.0f, 11.0f, 7.5f, 1.2f);
        nvgFillColor(vg, nvgRGBA(45, 75, 90, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgCircle(vg, -9.5f, 2.5f, 3.2f);
        nvgFillColor(vg, nvgRGBA(180, 185, 195, 255));
        nvgFill(vg);

        nvgBeginPath(vg);
        nvgCircle(vg, 9.5f, 0.0f, 1.4f);
        nvgCircle(vg, 12.0f, 2.5f, 1.4f);
        nvgCircle(vg, 9.5f, 5.0f, 1.4f);
        nvgCircle(vg, 7.0f, 2.5f, 1.4f);
        nvgFillColor(vg, nvgRGBA(255, 87, 34, 255));
        nvgFill(vg);
    }
}

bool isConsoleId(const std::string& id) {
    return id == "nes" || id == "snes" || id == "n64" || id == "gbc" || id == "gba" ||
           id == "nds" || id == "3ds" || id == "gamecube" || id == "wii" || id == "wiiu" ||
           id == "ps1" || id == "ps2" || id == "psp" || id == "psvita" ||
           id == "sega_ms" || id == "sega_gg" || id == "sega_md" || id == "sega_cd" ||
           id == "sega_32x" || id == "dreamcast";
}

} // namespace

void drawVectorIcon(NVGcontext* vg,
                    const std::string& id,
                    float cx,
                    float cy,
                    float scale,
                    NVGcolor color,
                    NVGcolor cutoutColor) {
    if (!vg) return;

    nvgSave(vg);
    nvgTranslate(vg, cx, cy);
    nvgScale(vg, scale, scale);
    nvgFillColor(vg, color);
    nvgStrokeColor(vg, color);
    nvgLineCap(vg, NVG_ROUND);
    nvgLineJoin(vg, NVG_ROUND);

    if (isConsoleId(id)) {
        drawConsoleIcon(vg, id);
        nvgRestore(vg);
        return;
    }

    // ---- Shared & PC Catalog Icons -----------------------------------------
    if (id == "all_catalog" || id == "hb_all") {
        float s = 11.0f, g = 5.0f;
        for (int r = 0; r < 2; ++r) {
            for (int c = 0; c < 2; ++c) {
                nvgBeginPath(vg);
                nvgRoundedRect(vg, -s - g * 0.5f + c * (s + g),
                                  -s - g * 0.5f + r * (s + g),
                                  s, s, 2.5f);
                nvgFill(vg);
            }
        }
    } else if (id == "new_release") {
        nvgBeginPath(vg);
        nvgMoveTo(vg, 0.0f, -19.0f);
        nvgQuadTo(vg, 3.5f, -3.5f, 19.0f, 0.0f);
        nvgQuadTo(vg, 3.5f, 3.5f, 0.0f, 19.0f);
        nvgQuadTo(vg, -3.5f, 3.5f, -19.0f, 0.0f);
        nvgQuadTo(vg, -3.5f, -3.5f, 0.0f, -19.0f);
        nvgClosePath(vg);
        nvgFill(vg);
    } else if (id == "collections") {
        // Stacked cards / archive box
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -12.0f, -15.0f, 24.0f, 6.0f, 2.0f);
        nvgRoundedRect(vg, -15.0f, -7.0f, 30.0f, 21.0f, 3.5f);
        nvgFill(vg);
        nvgFillColor(vg, cutoutColor);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -6.0f, 1.0f, 12.0f, 4.0f, 1.5f);
        nvgFill(vg);
    } else if (id == "racing" || id == "retro-racing") {
        nvgStrokeWidth(vg, 3.2f);
        nvgBeginPath(vg);
        nvgMoveTo(vg, -14.0f, -17.0f);
        nvgLineTo(vg, -14.0f, 17.0f);
        nvgStroke(vg);
        const float fx = -12.0f, fy = -16.0f, cell = 6.5f;
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                if ((r + c) % 2 != 0) continue;
                nvgBeginPath(vg);
                nvgRect(vg, fx + c * cell, fy + r * cell, cell, cell);
                nvgFill(vg);
            }
        }
        nvgBeginPath(vg);
        nvgRect(vg, fx, fy, cell * 4.0f, cell * 4.0f);
        nvgStrokeWidth(vg, 1.6f);
        nvgStroke(vg);
    } else if (id == "arcade" || id == "retro-arcade") {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -16.0f, 3.0f, 32.0f, 14.0f, 3.5f);
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgMoveTo(vg, 0.0f, 3.0f);
        nvgLineTo(vg, 0.0f, -11.0f);
        nvgStrokeWidth(vg, 3.8f);
        nvgStroke(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, 0.0f, -12.0f, 8.0f);
        nvgFill(vg);
    } else if (id == "puzzle" || id == "retro-puzzle") {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -12.0f, -12.0f, 24.0f, 24.0f, 3.0f);
        nvgCircle(vg, 0.0f, -12.0f, 5.0f);
        nvgCircle(vg, 12.0f, 0.0f, 5.0f);
        nvgFill(vg);
    } else if (id == "adventure" || id == "retro-adventure") {
        // Compass / map diamond
        nvgStrokeWidth(vg, 2.8f);
        nvgBeginPath(vg);
        nvgCircle(vg, 0.0f, 0.0f, 16.0f);
        nvgStroke(vg);
        nvgBeginPath(vg);
        nvgMoveTo(vg, 8.0f, -8.0f);
        nvgLineTo(vg, 2.5f, 2.5f);
        nvgLineTo(vg, -8.0f, 8.0f);
        nvgLineTo(vg, -2.5f, -2.5f);
        nvgClosePath(vg);
        nvgFill(vg);
    } else if (id == "hidden-object") {
        // Magnifying glass
        nvgStrokeWidth(vg, 3.6f);
        nvgBeginPath(vg);
        nvgCircle(vg, -3.0f, -3.0f, 11.0f);
        nvgMoveTo(vg, 5.0f, 5.0f);
        nvgLineTo(vg, 16.0f, 16.0f);
        nvgStroke(vg);
    } else if (id == "rpg" || id == "retro-rpg") {
        nvgBeginPath(vg);
        nvgMoveTo(vg, 0.0f, -18.0f);
        nvgLineTo(vg, 15.0f, -5.5f);
        nvgLineTo(vg, 0.0f, 18.0f);
        nvgLineTo(vg, -15.0f, -5.5f);
        nvgClosePath(vg);
        nvgFill(vg);
    } else if (id == "simulators" || id == "retro-simulators") {
        // Steering / cockpit wheel / sliders gauge
        nvgStrokeWidth(vg, 3.2f);
        nvgBeginPath(vg);
        nvgCircle(vg, 0.0f, 0.0f, 15.0f);
        nvgMoveTo(vg, -15.0f, 0.0f);
        nvgLineTo(vg, 15.0f, 0.0f);
        nvgMoveTo(vg, 0.0f, 0.0f);
        nvgLineTo(vg, 0.0f, 15.0f);
        nvgStroke(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, 0.0f, 0.0f, 4.5f);
        nvgFill(vg);
    } else if (id == "horror") {
        nvgBeginPath(vg);
        nvgCircle(vg, 0.0f, -3.0f, 14.0f);
        nvgRoundedRect(vg, -8.0f, 4.0f, 16.0f, 12.0f, 2.0f);
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, -5.5f, -3.0f, 3.5f);
        nvgCircle(vg, 5.5f, -3.0f, 3.5f);
        nvgFillColor(vg, cutoutColor);
        nvgFill(vg);
    } else if (id == "strategy-tbs" || id == "strategy-rts" || id == "retro-strategy") {
        // Rook / strategy castle
        nvgBeginPath(vg);
        nvgRect(vg, -12.0f, -14.0f, 24.0f, 6.0f);
        nvgRect(vg, -9.0f, -8.0f, 18.0f, 15.0f);
        nvgRect(vg, -13.0f, 7.0f, 26.0f, 8.0f);
        nvgFill(vg);
        if (id == "strategy-rts") {
            // Lightning bolt cutout for real-time
            nvgFillColor(vg, cutoutColor);
            nvgBeginPath(vg);
            nvgMoveTo(vg, 2.0f, -11.0f);
            nvgLineTo(vg, -4.0f, 0.0f);
            nvgLineTo(vg, 1.0f, 0.0f);
            nvgLineTo(vg, -2.0f, 9.0f);
            nvgLineTo(vg, 5.0f, -2.0f);
            nvgLineTo(vg, 0.0f, -2.0f);
            nvgClosePath(vg);
            nvgFill(vg);
        }
    } else if (id == "action-fps") {
        // Crosshair target
        nvgStrokeWidth(vg, 3.2f);
        nvgBeginPath(vg);
        nvgCircle(vg, 0.0f, 0.0f, 13.0f);
        nvgMoveTo(vg, -19.0f, 0.0f); nvgLineTo(vg, 19.0f, 0.0f);
        nvgMoveTo(vg, 0.0f, -19.0f); nvgLineTo(vg, 0.0f, 19.0f);
        nvgStroke(vg);
    } else if (id == "action-tps" || id == "retro-action") {
        // Crossed swords
        nvgStrokeWidth(vg, 3.4f);
        nvgBeginPath(vg);
        nvgMoveTo(vg, -15.0f, -15.0f); nvgLineTo(vg, 15.0f, 15.0f);
        nvgMoveTo(vg, 15.0f, -15.0f);  nvgLineTo(vg, -15.0f, 15.0f);
        nvgMoveTo(vg, -11.0f, -4.0f); nvgLineTo(vg, -4.0f, -11.0f);
        nvgMoveTo(vg, 11.0f, -4.0f);  nvgLineTo(vg, 4.0f, -11.0f);
        nvgStroke(vg);

    // ---- Homebrew Category Icons -------------------------------------------
    } else if (id == "hb_apps") {
        // Window with top bar + utility sliders
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -16.0f, -13.0f, 32.0f, 26.0f, 4.0f);
        nvgFill(vg);
        nvgFillColor(vg, cutoutColor);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -12.0f, -5.0f, 24.0f, 14.0f, 2.0f);
        nvgFill(vg);
    } else if (id == "hb_games") {
        // Gamepad silhouette
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -17.0f, -10.0f, 34.0f, 20.0f, 7.0f);
        nvgFill(vg);
        nvgFillColor(vg, cutoutColor);
        nvgBeginPath(vg);
        nvgRect(vg, -12.0f, -2.0f, 7.0f, 3.5f);
        nvgRect(vg, -10.2f, -3.8f, 3.5f, 7.0f);
        nvgCircle(vg, 8.5f, -2.0f, 2.3f);
        nvgCircle(vg, 12.2f, 2.0f, 2.3f);
        nvgFill(vg);
    } else if (id == "hb_emus" || id == "retro_emulators") {
        // Cartridge + controller chip
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -13.0f, -16.0f, 26.0f, 32.0f, 3.5f);
        nvgFill(vg);
        nvgFillColor(vg, cutoutColor);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -9.0f, -11.0f, 18.0f, 12.0f, 2.0f);
        nvgRect(vg, -8.0f, 6.0f, 16.0f, 6.0f);
        nvgFill(vg);
    } else if (id == "hb_overlays") {
        // Stacked floating overlay panes
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -16.0f, -14.0f, 22.0f, 17.0f, 3.0f);
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -5.0f, -3.0f, 22.0f, 17.0f, 3.0f);
        nvgFillColor(vg, cutoutColor);
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -4.0f, -2.0f, 20.0f, 15.0f, 2.5f);
        nvgFillColor(vg, color);
        nvgFill(vg);
    } else if (id == "hb_sysmodules" || id == "hb_manage_sysmodules") {
        // Microchip with pins
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -11.0f, -11.0f, 22.0f, 22.0f, 3.5f);
        nvgFill(vg);
        nvgStrokeWidth(vg, 2.6f);
        nvgBeginPath(vg);
        for (int i = -1; i <= 1; ++i) {
            float p = i * 6.0f;
            nvgMoveTo(vg, p, -16.0f); nvgLineTo(vg, p, -11.0f);
            nvgMoveTo(vg, p, 11.0f);  nvgLineTo(vg, p, 16.0f);
            nvgMoveTo(vg, -16.0f, p); nvgLineTo(vg, -11.0f, p);
            nvgMoveTo(vg, 11.0f, p);  nvgLineTo(vg, 16.0f, p);
        }
        nvgStroke(vg);
        nvgFillColor(vg, cutoutColor);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -5.0f, -5.0f, 10.0f, 10.0f, 1.5f);
        nvgFill(vg);
    } else if (id == "hb_themes") {
        // Paint palette / swatch
        nvgBeginPath(vg);
        nvgCircle(vg, 0.0f, 0.0f, 15.5f);
        nvgFill(vg);
        nvgFillColor(vg, cutoutColor);
        nvgBeginPath(vg);
        nvgCircle(vg, -5.5f, -5.0f, 2.6f);
        nvgCircle(vg, 3.0f, -7.0f, 2.6f);
        nvgCircle(vg, 7.5f, 0.0f, 2.6f);
        nvgCircle(vg, -4.5f, 6.0f, 3.4f);
        nvgFill(vg);
    } else if (id == "hb_installed") {
        // Checkmark in rounded box
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -15.0f, -15.0f, 30.0f, 30.0f, 6.0f);
        nvgFill(vg);
        nvgStrokeColor(vg, cutoutColor);
        nvgStrokeWidth(vg, 3.8f);
        nvgBeginPath(vg);
        nvgMoveTo(vg, -8.0f, 0.5f);
        nvgLineTo(vg, -2.0f, 6.5f);
        nvgLineTo(vg, 9.0f, -6.5f);
        nvgStroke(vg);

    // ---- Retro Emulator Manager Group Icons --------------------------------
    } else if (id == "retro_tico") {
        // Play triangle inside rounded frame
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -15.0f, -15.0f, 30.0f, 30.0f, 6.0f);
        nvgFill(vg);
        nvgFillColor(vg, cutoutColor);
        nvgBeginPath(vg);
        nvgMoveTo(vg, -5.0f, -8.0f);
        nvgLineTo(vg, 9.0f, 0.0f);
        nvgLineTo(vg, -5.0f, 8.0f);
        nvgClosePath(vg);
        nvgFill(vg);
    } else if (id == "retro_standalone") {
        // Dual handhelds / standalone boxes
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -16.0f, -10.0f, 32.0f, 20.0f, 5.0f);
        nvgFill(vg);
        nvgFillColor(vg, cutoutColor);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -10.0f, -6.0f, 20.0f, 12.0f, 2.0f);
        nvgFill(vg);
    } else if (id == "retro_bios") {
        // Key / system lock
        nvgStrokeWidth(vg, 3.4f);
        nvgBeginPath(vg);
        nvgCircle(vg, -6.0f, -2.0f, 7.5f);
        nvgMoveTo(vg, 1.5f, -2.0f);
        nvgLineTo(vg, 16.0f, -2.0f);
        nvgMoveTo(vg, 10.0f, -2.0f);
        nvgLineTo(vg, 10.0f, 5.0f);
        nvgMoveTo(vg, 15.0f, -2.0f);
        nvgLineTo(vg, 15.0f, 6.0f);
        nvgStroke(vg);
    } else if (id == "retro_other") {
        // 3 horizontal dots / package
        nvgBeginPath(vg);
        nvgCircle(vg, -11.0f, 0.0f, 4.0f);
        nvgCircle(vg, 0.0f, 0.0f, 4.0f);
        nvgCircle(vg, 11.0f, 0.0f, 4.0f);
        nvgFill(vg);
    } else if (id == "pc_autorun") {
        // Wine/launcher window + play triangle
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -16.0f, -13.0f, 32.0f, 26.0f, 4.5f);
        nvgFill(vg);
        nvgFillColor(vg, cutoutColor);
        nvgBeginPath(vg);
        nvgRect(vg, -12.0f, -9.0f, 24.0f, 3.0f);
        nvgMoveTo(vg, -4.0f, -2.0f);
        nvgLineTo(vg, 8.0f, 3.5f);
        nvgLineTo(vg, -4.0f, 9.0f);
        nvgClosePath(vg);
        nvgFill(vg);
    } else if (id == "favorites") {
        // 5-point star
        nvgBeginPath(vg);
        for (int i = 0; i < 5; ++i) {
            float a1 = i * (kPi * 2.0f / 5.0f) - kPi * 0.5f;
            float a2 = a1 + kPi / 5.0f;
            float x1 = std::cos(a1) * 17.5f, y1 = std::sin(a1) * 17.5f;
            float x2 = std::cos(a2) * 7.5f, y2 = std::sin(a2) * 7.5f;
            if (i == 0) nvgMoveTo(vg, x1, y1);
            else nvgLineTo(vg, x1, y1);
            nvgLineTo(vg, x2, y2);
        }
        nvgClosePath(vg);
        nvgFill(vg);
    } else if (id == "top_100") {
        // Trophy cup
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -11.0f, -16.0f, 22.0f, 15.0f, 3.0f);
        nvgRect(vg, -3.5f, -1.0f, 7.0f, 10.0f);
        nvgRoundedRect(vg, -12.0f, 9.0f, 24.0f, 5.0f, 1.5f);
        nvgFill(vg);
        nvgStrokeWidth(vg, 2.6f);
        nvgBeginPath(vg);
        nvgCircle(vg, -11.0f, -9.0f, 5.5f);
        nvgCircle(vg, 11.0f, -9.0f, 5.5f);
        nvgStroke(vg);
    } else if (id == "russian") {
        // Globe meridians
        nvgStrokeWidth(vg, 2.6f);
        nvgBeginPath(vg);
        nvgCircle(vg, 0.0f, 0.0f, 15.5f);
        nvgMoveTo(vg, -15.5f, 0.0f); nvgLineTo(vg, 15.5f, 0.0f);
        nvgMoveTo(vg, -12.0f, -7.5f); nvgLineTo(vg, 12.0f, -7.5f);
        nvgMoveTo(vg, -12.0f, 7.5f); nvgLineTo(vg, 12.0f, 7.5f);
        nvgStroke(vg);
        nvgBeginPath(vg);
        nvgEllipse(vg, 0.0f, 0.0f, 7.0f, 15.5f);
        nvgStroke(vg);
    } else if (id == "hacks") {
        // Lightning bolt / mod spark
        nvgBeginPath(vg);
        nvgMoveTo(vg, 3.0f, -17.0f);
        nvgLineTo(vg, -11.0f, 1.0f);
        nvgLineTo(vg, -1.0f, 1.0f);
        nvgLineTo(vg, -4.0f, 17.0f);
        nvgLineTo(vg, 11.0f, -2.0f);
        nvgLineTo(vg, 1.0f, -2.0f);
        nvgClosePath(vg);
        nvgFill(vg);
    } else if (id == "platformer") {
        // Jump arc over platform
        nvgBeginPath(vg);
        nvgRect(vg, -15.0f, 9.5f, 30.0f, 5.0f);
        nvgFill(vg);
        nvgStrokeWidth(vg, 3.2f);
        nvgBeginPath(vg);
        nvgMoveTo(vg, -12.0f, 3.0f);
        nvgQuadTo(vg, 0.0f, -19.0f, 12.0f, 3.0f);
        nvgStroke(vg);
    } else if (id == "fighting") {
        // Boxing / clash fist diamond
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -15.0f, -11.0f, 13.0f, 20.0f, 4.0f);
        nvgRoundedRect(vg, 2.0f, -9.0f, 13.0f, 20.0f, 4.0f);
        nvgFill(vg);
        nvgStrokeColor(vg, cutoutColor);
        nvgStrokeWidth(vg, 2.2f);
        nvgBeginPath(vg);
        nvgMoveTo(vg, 0.0f, -16.0f); nvgLineTo(vg, 0.0f, 16.0f);
        nvgStroke(vg);
    } else if (id == "sports") {
        // Ball with seams
        nvgBeginPath(vg);
        nvgCircle(vg, 0.0f, 0.0f, 15.5f);
        nvgFill(vg);
        nvgStrokeColor(vg, cutoutColor);
        nvgStrokeWidth(vg, 2.6f);
        nvgBeginPath(vg);
        nvgMoveTo(vg, -15.0f, 0.0f); nvgLineTo(vg, 15.0f, 0.0f);
        nvgMoveTo(vg, 0.0f, -15.0f); nvgLineTo(vg, 0.0f, 15.0f);
        nvgStroke(vg);
    } else if (id == "music") {
        // Musical eighth note
        nvgBeginPath(vg);
        nvgCircle(vg, -7.0f, 10.0f, 5.5f);
        nvgCircle(vg, 8.0f, 7.0f, 5.5f);
        nvgFill(vg);
        nvgStrokeWidth(vg, 3.2f);
        nvgBeginPath(vg);
        nvgMoveTo(vg, -2.5f, 10.0f); nvgLineTo(vg, -2.5f, -13.0f);
        nvgLineTo(vg, 12.5f, -16.0f); nvgLineTo(vg, 12.5f, 7.0f);
        nvgStroke(vg);
    } else if (id == "stealth") {
        // Eye / mask stealth icon
        nvgStrokeWidth(vg, 3.0f);
        nvgBeginPath(vg);
        nvgMoveTo(vg, -17.0f, 0.0f);
        nvgQuadTo(vg, 0.0f, -13.0f, 17.0f, 0.0f);
        nvgQuadTo(vg, 0.0f, 13.0f, -17.0f, 0.0f);
        nvgFill(vg);
        nvgFillColor(vg, cutoutColor);
        nvgBeginPath(vg);
        nvgCircle(vg, 0.0f, 0.0f, 5.5f);
        nvgFill(vg);
    } else if (id == "metroidvania") {
        // Concentric rings
        nvgStrokeWidth(vg, 3.4f);
        nvgBeginPath(vg);
        nvgCircle(vg, 0.0f, 0.0f, 15.0f);
        nvgStroke(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, 0.0f, 0.0f, 7.5f);
        nvgStroke(vg);
    } else if (id == "party") {
        // Overlapping cards/tiles
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -15.5f, -11.0f, 19.0f, 13.0f, 3.0f);
        nvgRoundedRect(vg, -3.5f, 1.0f, 19.0f, 13.0f, 3.0f);
        nvgFill(vg);
    } else if (id == "visual_novel") {
        // Speech bubble
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -16.0f, -13.0f, 32.0f, 21.0f, 5.0f);
        nvgMoveTo(vg, -6.0f, 8.0f);
        nvgLineTo(vg, -11.0f, 16.0f);
        nvgLineTo(vg, 2.0f, 8.0f);
        nvgFill(vg);
    } else if (id == "roguelike") {
        // Die with 5 pips
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -13.0f, -13.0f, 26.0f, 26.0f, 5.0f);
        nvgFill(vg);
        nvgFillColor(vg, cutoutColor);
        nvgBeginPath(vg);
        nvgCircle(vg, -6.5f, -6.5f, 2.4f);
        nvgCircle(vg, 6.5f, 6.5f, 2.4f);
        nvgCircle(vg, 0.0f, 0.0f, 2.4f);
        nvgCircle(vg, 6.5f, -6.5f, 2.4f);
        nvgCircle(vg, -6.5f, 6.5f, 2.4f);
        nvgFill(vg);
    } else if (id == "card_board") {
        // Playing card with diamond
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -12.0f, -16.0f, 24.0f, 32.0f, 3.5f);
        nvgFill(vg);
        nvgFillColor(vg, cutoutColor);
        nvgBeginPath(vg);
        nvgMoveTo(vg, 0.0f, -7.0f);
        nvgLineTo(vg, 6.0f, 0.0f);
        nvgLineTo(vg, 0.0f, 7.0f);
        nvgLineTo(vg, -6.0f, 0.0f);
        nvgClosePath(vg);
        nvgFill(vg);
    } else if (id == "education") {
        // Open book
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -16.0f, -11.0f, 14.5f, 22.0f, 2.5f);
        nvgRoundedRect(vg, 1.5f, -11.0f, 14.5f, 22.0f, 2.5f);
        nvgFill(vg);
    } else if (id == "point_and_click") {
        // Pointer cursor arrow
        nvgBeginPath(vg);
        nvgMoveTo(vg, -9.0f, -15.0f);
        nvgLineTo(vg, 12.0f, 1.0f);
        nvgLineTo(vg, 2.0f, 3.0f);
        nvgLineTo(vg, 7.0f, 14.0f);
        nvgLineTo(vg, 2.0f, 16.0f);
        nvgLineTo(vg, -3.0f, 5.0f);
        nvgLineTo(vg, -9.0f, 11.0f);
        nvgClosePath(vg);
        nvgFill(vg);
    } else {
        // Generic gamepad fallback (also covers "pc_generic" and unknown)
        nvgBeginPath(vg);
        nvgRoundedRect(vg, -17.0f, -10.0f, 34.0f, 20.0f, 7.0f);
        nvgFill(vg);
        nvgFillColor(vg, cutoutColor);
        nvgBeginPath(vg);
        nvgRect(vg, -12.0f, -2.0f, 7.0f, 3.0f);
        nvgRect(vg, -10.0f, -4.0f, 3.0f, 7.0f);
        nvgCircle(vg, 9.0f, -2.0f, 2.2f);
        nvgCircle(vg, 12.5f, 2.0f, 2.2f);
        nvgFill(vg);
    }

    nvgRestore(vg);
}

} // namespace ui
