// Handheld Phone module. Replace src/mod/MyMod.cpp in the LeviLauncher mod template with this.
// Client side only: it draws a HUD overlay and reads touches; it sends nothing to servers.
#include "mod/MyMod.h"

#include <pl/Input.hpp>
#include <pl/Mod.hpp>
#include <pl/ModMenu.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {
constexpr const char *kModule = "handphone.phone";
constexpr int W = 200, H = 320;
using Clock = std::chrono::steady_clock;

enum class App { Home, Time, Calc, Timer, Torch };

std::mutex gLock;
std::atomic<bool> gOn{false}, gRun{false}, gDirty{true};
std::thread gThread;
float gX = 80, gY = 200, gScale = 2.0f;
App gApp = App::Home;
int gPointer = -1;

std::string gEntry = "0";
double gStored = 0;
char gOp = 0;
bool gFresh = true;

bool gTiming = false;
double gElapsed = 0;
Clock::time_point gStart;

std::vector<unsigned char> gPix(W * H * 4);

void rect(int x, int y, int w, int h, unsigned rgb) {
    for (int j = std::max(y, 0); j < std::min(y + h, H); ++j)
        for (int i = std::max(x, 0); i < std::min(x + w, W); ++i) {
            unsigned char *p = &gPix[(j * W + i) * 4];
            p[0] = rgb >> 16; p[1] = rgb >> 8; p[2] = rgb; p[3] = 255;
        }
}

// 3x5 font: one octal digit per row.
void text(int x, int y, const std::string &s, int size, unsigned rgb) {
    static const std::string keys = "0123456789ACEHIKLMOPRSTU:.+-*/=";
    static const unsigned font[] = {
        075557, 026227, 071747, 071717, 055711, 074717, 074757, 071111, 075757, 075717,
        025755, 074447, 074747, 055755, 072227, 055655, 044447, 057755, 075557, 075744,
        065655, 074717, 072222, 055557, 002020, 000002, 002720, 000700, 005250, 011244,
        007070};
    for (char c : s) {
        auto k = keys.find(c);
        if (k != std::string::npos)
            for (int r = 0; r < 5; ++r)
                for (int b = 0; b < 3; ++b)
                    if (font[k] >> ((4 - r) * 3 + (2 - b)) & 1)
                        rect(x + b * size, y + r * size, size, size, rgb);
        x += 4 * size;
    }
}

const char *kCalcKeys = "789/456*123-C0=+";

double seconds() {
    return gElapsed + (gTiming ? std::chrono::duration<double>(Clock::now() - gStart).count() : 0);
}

// Screen area: x 40..180, y 20..280. Home button: y 282..300.
void paint() {
    std::fill(gPix.begin(), gPix.end(), 0);
    // blocky hand behind the phone
    rect(4, 150, 34, 120, 0xd8d8d8);
    rect(16, 250, 60, 70, 0xc4c4c4);
    rect(32, 12, 156, 296, 0x15151a);
    rect(40, 20, 140, 260, gApp == App::Torch ? 0xffffff : 0x1d4e6b);
    for (int i = 0; i < 4; ++i) rect(184, 110 + i * 34, 14, 28, 0xe6e6e6); // fingers
    rect(20, 190, 24, 60, 0xe6e6e6); // thumb
    rect(88, 288, 44, 6, 0xbbbbbb);  // home bar

    char buf[32];
    std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_r(&now, &tm);

    if (gApp == App::Home) {
        std::snprintf(buf, sizeof buf, "%02d:%02d", tm.tm_hour, tm.tm_min);
        text(80, 34, buf, 3, 0xffffff);
        const char *names[] = {"TIME", "CALC", "TIMER", "TORCH"};
        const unsigned colors[] = {0x333333, 0xf28c28, 0x2eaf5b, 0xd9b310};
        for (int i = 0; i < 4; ++i) {
            int x = 52 + (i % 2) * 68, y = 70 + (i / 2) * 70;
            rect(x, y, 48, 48, colors[i]);
            text(x + 4, y + 54, names[i], 2, 0xffffff);
        }
    } else if (gApp == App::Time) {
        std::snprintf(buf, sizeof buf, "%02d:%02d:%02d", tm.tm_hour, tm.tm_min, tm.tm_sec);
        text(48, 120, buf, 4, 0xffffff);
    } else if (gApp == App::Calc) {
        std::string shown = gEntry.substr(0, 11);
        text(172 - int(shown.size()) * 12, 40, shown, 3, 0xffffff);
        for (int i = 0; i < 16; ++i) {
            int x = 40 + (i % 4) * 35, y = 80 + (i / 4) * 50;
            rect(x + 2, y + 2, 31, 46, i % 4 == 3 ? 0xf28c28 : 0x444444);
            text(x + 12, y + 17, std::string(1, kCalcKeys[i]), 3, 0xffffff);
        }
    } else if (gApp == App::Timer) {
        std::snprintf(buf, sizeof buf, "%.1f", seconds());
        text(60, 80, buf, 5, 0xffffff);
        rect(55, 150, 110, 45, gTiming ? 0xc0392b : 0x2eaf5b);
        text(86, 164, gTiming ? "STOP" : "START", 3, 0xffffff);
        rect(55, 210, 110, 45, 0x555555);
        text(82, 224, "RESET", 3, 0xffffff);
    }
}

void calcPress(char k) {
    if (k >= '0' && k <= '9') {
        if (gFresh || gEntry == "0") gEntry = std::string(1, k);
        else if (gEntry.size() < 9) gEntry += k;
        gFresh = false;
        return;
    }
    if (k == 'C') { gEntry = "0"; gStored = 0; gOp = 0; gFresh = true; return; }
    double v = std::atof(gEntry.c_str());
    if (gOp && !gFresh) {
        if (gOp == '+') v = gStored + v;
        if (gOp == '-') v = gStored - v;
        if (gOp == '*') v = gStored * v;
        if (gOp == '/') v = v != 0 ? gStored / v : 0;
        char buf[32];
        std::snprintf(buf, sizeof buf, "%.9g", v);
        gEntry = buf;
    }
    gStored = std::atof(gEntry.c_str());
    gOp = k == '=' ? 0 : k;
    gFresh = true;
}

void tap(int x, int y) {
    if (y >= 280) { gApp = App::Home; return; }
    if (x < 40 || x >= 180 || y < 20) return;
    if (gApp == App::Home) {
        if (y >= 70 && y < 210 && x >= 52)
            gApp = static_cast<App>(1 + ((y - 70) / 70) * 2 + (x >= 114));
    } else if (gApp == App::Calc) {
        if (y >= 80) calcPress(kCalcKeys[std::min((y - 80) / 50, 3) * 4 + (x - 40) / 35]);
    } else if (gApp == App::Timer && x >= 55 && x < 165) {
        if (y >= 150 && y < 195) {
            if (gTiming) gElapsed = seconds();
            else gStart = Clock::now();
            gTiming = !gTiming;
        } else if (y >= 210 && y < 255) {
            gTiming = false;
            gElapsed = 0;
        }
    }
}

void show() {
    static int flip = 0;
    std::vector<pl::modmenu::DrawCommand> commands;
    if (gOn) {
        const std::string id = (flip ^= 1) ? "handphone.a" : "handphone.b";
        paint();
        pl::modmenu::registerImage(id, gPix, W, H);
        pl::modmenu::DrawCommand c{};
        c.type = pl::modmenu::DrawCommandType::Image;
        c.x = gX; c.y = gY; c.w = W * gScale; c.h = H * gScale;
        c.imageId = id;
        commands.push_back(c);
    }
    pl::modmenu::submitDrawCommands(kModule, commands);
}

void loop() {
    int ticks = 0;
    while (gRun) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        std::lock_guard<std::mutex> g(gLock);
        ++ticks;
        bool live = gOn && ((gTiming && gApp == App::Timer && ticks % 2 == 0) || ticks % 20 == 0);
        if (gDirty.exchange(false) || live) show();
    }
}

bool onTouch(const pl::input::TouchEvent &e) {
    std::lock_guard<std::mutex> g(gLock);
    if (!gRun || !gOn) return false;
    const int action = e.action & 0xff;
    if (action == 0 || action == 5) { // finger down
        const float x = (e.x - gX) / gScale, y = (e.y - gY) / gScale;
        if (x < 32 || x >= 188 || y < 12 || y >= 308) return false;
        gPointer = e.pointerId;
        tap(int(x), int(y));
        gDirty = true;
        return true;
    }
    if (e.pointerId != gPointer) return false;
    if (action == 1 || action == 3 || action == 6) gPointer = -1;
    return true;
}
} // namespace

namespace clange_me {

ClangeMeMod &ClangeMeMod::instance() {
    static ClangeMeMod instance;
    return instance;
}

ClangeMeMod::ClangeMeMod() : mSelf(*ll::mod::NativeMod::current()) {}

bool ClangeMeMod::load() { return true; }

bool ClangeMeMod::enable() {
    const bool ok =
        pl::modmenu::ModuleBuilder(kModule, "Hand Phone")
            .modId(getSelf().getId())
            .description("A working handheld phone on your screen.")
            .defaultEnabled(false)
            .onToggle([](auto, bool on) { gOn = on; gDirty = true; })
            .config("x", "Position X", pl::modmenu::ConfigType::SliderInt, "80", "0", "2000")
            .config("y", "Position Y", pl::modmenu::ConfigType::SliderInt, "200", "0", "1200")
            .config("size", "Size %", pl::modmenu::ConfigType::SliderInt, "200", "80", "350")
            .onConfigChanged([](auto, auto key, auto value) {
                const std::string k(key), v(value);
                std::lock_guard<std::mutex> g(gLock);
                if (k == "x") gX = std::atof(v.c_str());
                if (k == "y") gY = std::atof(v.c_str());
                if (k == "size") gScale = std::max(0.8, std::atof(v.c_str()) / 100.0);
                gDirty = true;
            })
            .registerModule();
    if (!ok) return false;

    static bool touchRegistered = false; // the SDK has no unregister
    if (!touchRegistered) {
        pl::input::registerTouchCallback(onTouch);
        touchRegistered = true;
    }
    gRun = true;
    gThread = std::thread(loop);
    return true;
}

bool ClangeMeMod::disable() {
    gRun = false;
    if (gThread.joinable()) gThread.join();
    pl::modmenu::unregisterModule(kModule);
    return true;
}

bool ClangeMeMod::unload() { return true; }

} // namespace clange_me
