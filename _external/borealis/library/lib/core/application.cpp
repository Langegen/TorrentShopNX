/*
    Copyright 2019-2020 natinusala
    Copyright 2019 p-sam
    Copyright 2020 WerWolv
    Copyright 2021 XITRIX

    Licensed under the Apache License, Version 2.0 (the "License");
    you may not use this file except in compliance with the License.
    You may obtain a copy of the License at

        http://www.apache.org/licenses/LICENSE-2.0

    Unless required by applicable law or agreed to in writing, software
    distributed under the License is distributed on an "AS IS" BASIS,
    WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
    See the License for the specific language governing permissions and
    limitations under the License.
*/

#include <cstdio>
#include <cstdlib>
#include <cmath>
#if defined(_WIN32)
#include <windows.h>
#endif
#include <yoga/YGNode.h>
#include <yoga/event/event.h>

#include <algorithm>
#include <borealis/core/application.hpp>
#include <borealis/core/font.hpp>
#include <borealis/core/i18n.hpp>
#include <borealis/core/thread.hpp>
#include <borealis/core/thread_pool.hpp>
#include <borealis/core/time.hpp>
#include <borealis/core/util.hpp>
#include <borealis/views/bottom_bar.hpp>
#include <borealis/views/button.hpp>
#include <borealis/views/cells/cell_bool.hpp>
#include <borealis/views/cells/cell_input.hpp>
#include <borealis/views/cells/cell_radio.hpp>
#include <borealis/views/cells/cell_selector.hpp>
#include <borealis/views/cells/cell_slider.hpp>
#include <borealis/views/h_scrolling_frame.hpp>
#include <borealis/views/header.hpp>
#include <borealis/views/hint.hpp>
#include <borealis/views/image.hpp>
#include <borealis/views/progress_spinner.hpp>

namespace util {
    void logLine(const std::string& line);
}
namespace uiwd {
    void logCurrentStack(const char* tag);
}
#include <borealis/views/rectangle.hpp>
#include <borealis/views/recycler.hpp>
#include <borealis/views/sidebar.hpp>
#include <borealis/views/slider.hpp>
#include <borealis/views/tab_frame.hpp>
#include <borealis/views/widgets/account.hpp>
#include <borealis/views/widgets/battery.hpp>
#include <borealis/views/widgets/wireless.hpp>
#include <borealis/views/debug_layer.hpp>
#include <stdexcept>
#include <string>

#ifndef YG_ENABLE_EVENTS
#error Please enable Yoga events with the YG_ENABLE_EVENTS define
#endif

#include <chrono>
#include <set>
#include <thread>
#include <vector>
#include <cmath>
#include <stb_image.h>

#define BUTTOM_REPEAT_TRIGGER 220000 // 220ms
#define BUTTON_REPEAT_DELAY   100000 // 100 ms

// Held navigation: 90 ms steps, speeding up to 55 ms between 1 s and 2 s of hold
#define NAV_REPEAT_DELAY       90000
#define NAV_REPEAT_DELAY_FAST  55000
#define NAV_REPEAT_ACCEL_START 1000000
#define NAV_REPEAT_ACCEL_END   2000000

// A press buffered during a screen transition is replayed only if it is this fresh
#define BUFFERED_PRESS_MAX_AGE 350000

namespace brls
{

static bool isNavigationButton(ControllerButton button)
{
    return button == BUTTON_NAV_UP || button == BUTTON_NAV_DOWN || button == BUTTON_NAV_LEFT || button == BUTTON_NAV_RIGHT;
}

static Time navRepeatInterval(Time heldFor)
{
    if (heldFor <= NAV_REPEAT_ACCEL_START)
        return NAV_REPEAT_DELAY;
    if (heldFor >= NAV_REPEAT_ACCEL_END)
        return NAV_REPEAT_DELAY_FAST;
    float t = (float)(heldFor - NAV_REPEAT_ACCEL_START) / (float)(NAV_REPEAT_ACCEL_END - NAV_REPEAT_ACCEL_START);
    return (Time)(NAV_REPEAT_DELAY + (NAV_REPEAT_DELAY_FAST - NAV_REPEAT_DELAY) * t);
}

static std::string s_globalWallpaperPath;
static int s_globalWallpaperImage = 0;
static bool s_globalWallpaperReload = true;
static float s_globalWallpaperDimming = 0.0f;
static float s_globalWallpaperMainMenuDim = 0.28f;
static int s_globalWallpaperBlur = 0;

static void fastStackBlurRGBA(unsigned char* pix, int w, int h, int radius) {
    if (radius < 1 || !pix || w <= 0 || h <= 0) return;

    int wm = w - 1;
    int hm = h - 1;
    int wh = w * h;
    int div = radius + radius + 1;
    int div_sum = (radius + 1) * (radius + 1);

    std::vector<int> r(wh), g(wh), b(wh), a(wh);
    std::vector<int> vmin(std::max(w, h));

    int rsum, gsum, bsum, asum, x, y, i, p, yp, yi, yw;
    yw = yi = 0;

    std::vector<int> stack(div * 4);
    int stackpointer;
    int stackstart;
    int rbs;
    int r1 = radius + 1;
    int routsum, goutsum, boutsum, aoutsum;
    int rinsum, ginsum, binsum, ainsum;

    for (y = 0; y < h; y++) {
        rinsum = ginsum = binsum = ainsum = routsum = goutsum = boutsum = aoutsum = rsum = gsum = bsum = asum = 0;
        for (i = -radius; i <= radius; i++) {
            p = (yi + std::min(wm, std::max(i, 0))) * 4;
            int s_idx = (i + radius) * 4;
            stack[s_idx]     = pix[p];
            stack[s_idx + 1] = pix[p + 1];
            stack[s_idx + 2] = pix[p + 2];
            stack[s_idx + 3] = pix[p + 3];

            rbs = r1 - std::abs(i);
            rsum += stack[s_idx]     * rbs;
            gsum += stack[s_idx + 1] * rbs;
            bsum += stack[s_idx + 2] * rbs;
            asum += stack[s_idx + 3] * rbs;

            if (i > 0) {
                rinsum += stack[s_idx];
                ginsum += stack[s_idx + 1];
                binsum += stack[s_idx + 2];
                ainsum += stack[s_idx + 3];
            } else {
                routsum += stack[s_idx];
                goutsum += stack[s_idx + 1];
                boutsum += stack[s_idx + 2];
                aoutsum += stack[s_idx + 3];
            }
        }
        stackpointer = radius;

        for (x = 0; x < w; x++) {
            r[yi] = std::clamp(rsum / div_sum, 0, 255);
            g[yi] = std::clamp(gsum / div_sum, 0, 255);
            b[yi] = std::clamp(bsum / div_sum, 0, 255);
            a[yi] = std::clamp(asum / div_sum, 0, 255);

            rsum -= routsum;
            gsum -= goutsum;
            bsum -= boutsum;
            asum -= aoutsum;

            stackstart = stackpointer - radius + div;
            int s_start_idx = (stackstart % div) * 4;

            routsum -= stack[s_start_idx];
            goutsum -= stack[s_start_idx + 1];
            boutsum -= stack[s_start_idx + 2];
            aoutsum -= stack[s_start_idx + 3];

            if (y == 0) {
                vmin[x] = std::min(x + radius + 1, wm);
            }
            p = (yw + vmin[x]) * 4;

            stack[s_start_idx]     = pix[p];
            stack[s_start_idx + 1] = pix[p + 1];
            stack[s_start_idx + 2] = pix[p + 2];
            stack[s_start_idx + 3] = pix[p + 3];

            rinsum += stack[s_start_idx];
            ginsum += stack[s_start_idx + 1];
            binsum += stack[s_start_idx + 2];
            ainsum += stack[s_start_idx + 3];

            rsum += rinsum;
            gsum += ginsum;
            bsum += binsum;
            asum += ainsum;

            stackpointer = (stackpointer + 1) % div;
            int sp_idx = (stackpointer % div) * 4;

            routsum += stack[sp_idx];
            goutsum += stack[sp_idx + 1];
            boutsum += stack[sp_idx + 2];
            aoutsum += stack[sp_idx + 3];

            rinsum -= stack[sp_idx];
            ginsum -= stack[sp_idx + 1];
            binsum -= stack[sp_idx + 2];
            ainsum -= stack[sp_idx + 3];

            yi++;
        }
        yw += w;
    }

    for (x = 0; x < w; x++) {
        rinsum = ginsum = binsum = ainsum = routsum = goutsum = boutsum = aoutsum = rsum = gsum = bsum = asum = 0;
        yp = -radius * w;
        for (i = -radius; i <= radius; i++) {
            yi = std::max(0, yp) + x;
            int s_idx = (i + radius) * 4;

            stack[s_idx]     = r[yi];
            stack[s_idx + 1] = g[yi];
            stack[s_idx + 2] = b[yi];
            stack[s_idx + 3] = a[yi];

            rbs = r1 - std::abs(i);

            rsum += r[yi] * rbs;
            gsum += g[yi] * rbs;
            bsum += b[yi] * rbs;
            asum += a[yi] * rbs;

            if (i > 0) {
                rinsum += stack[s_idx];
                ginsum += stack[s_idx + 1];
                binsum += stack[s_idx + 2];
                ainsum += stack[s_idx + 3];
            } else {
                routsum += stack[s_idx];
                goutsum += stack[s_idx + 1];
                boutsum += stack[s_idx + 2];
                aoutsum += stack[s_idx + 3];
            }

            if (i < hm) {
                yp += w;
            }
        }
        yi = x;
        stackpointer = radius;
        for (y = 0; y < h; y++) {
            p = yi * 4;
            pix[p]     = (unsigned char)std::clamp(rsum / div_sum, 0, 255);
            pix[p + 1] = (unsigned char)std::clamp(gsum / div_sum, 0, 255);
            pix[p + 2] = (unsigned char)std::clamp(bsum / div_sum, 0, 255);
            pix[p + 3] = (unsigned char)std::clamp(asum / div_sum, 0, 255);

            rsum -= routsum;
            gsum -= goutsum;
            bsum -= boutsum;
            asum -= aoutsum;

            stackstart = stackpointer - radius + div;
            int s_start_idx = (stackstart % div) * 4;

            routsum -= stack[s_start_idx];
            goutsum -= stack[s_start_idx + 1];
            boutsum -= stack[s_start_idx + 2];
            aoutsum -= stack[s_start_idx + 3];

            if (x == 0) {
                vmin[y] = std::min(y + r1, hm) * w;
            }
            p = x + vmin[y];

            stack[s_start_idx]     = r[p];
            stack[s_start_idx + 1] = g[p];
            stack[s_start_idx + 2] = b[p];
            stack[s_start_idx + 3] = a[p];

            rinsum += stack[s_start_idx];
            ginsum += stack[s_start_idx + 1];
            binsum += stack[s_start_idx + 2];
            ainsum += stack[s_start_idx + 3];

            rsum += rinsum;
            gsum += ginsum;
            bsum += binsum;
            asum += ainsum;

            stackpointer = (stackpointer + 1) % div;
            int sp_idx = (stackpointer % div) * 4;

            routsum += stack[sp_idx];
            goutsum += stack[sp_idx + 1];
            boutsum += stack[sp_idx + 2];
            aoutsum += stack[sp_idx + 3];

            rinsum -= stack[sp_idx];
            ginsum -= stack[sp_idx + 1];
            binsum -= stack[sp_idx + 2];
            ainsum -= stack[sp_idx + 3];

            yi += w;
        }
    }
}

bool Application::init()
{
    Application::inited        = false;
    Application::quitRequested = false;

    if (Application::ORIGINAL_WINDOW_WIDTH == 0)
        Application::ORIGINAL_WINDOW_WIDTH = 1280;
    if (Application::ORIGINAL_WINDOW_HEIGHT == 0)
        Application::ORIGINAL_WINDOW_HEIGHT = 720;

    // Init platform
    Application::platform = Platform::createPlatform();
    Application::notificationManager = new NotificationManager();

    if (!Application::platform)
    {
        fatal("Did not find a valid platform");
        return false;
    }

    Logger::info("Using platform {}", platform->getName());

    // Init i18n
    loadTranslations();

    Threading::start();

    Application::inited = true;

    return true;
}

void Application::createWindow(std::string windowTitle)
{
    if (!Application::inited)
    {
        fatal("Please call brls::Application::init() before calling brls::Application::createWindow().");
        return;
    }

    if (VideoContext::sizeW == 0 || VideoContext::sizeH == 0)
    {
        // Create a window with a default size and position
        Application::getPlatform()->createWindow(windowTitle, ORIGINAL_WINDOW_WIDTH, ORIGINAL_WINDOW_HEIGHT);
    }
    else
    {
        // Creates a window based on the window position and size data from the last non-full-screen mode
        Application::getPlatform()->createWindow(windowTitle, VideoContext::sizeW, VideoContext::sizeH,
            VideoContext::posX, VideoContext::posY);
    }

    // Load most commonly used sounds
    AudioPlayer* audioPlayer = Application::getAudioPlayer();
    for (enum Sound sound : {
             SOUND_FOCUS_CHANGE,
             SOUND_FOCUS_ERROR,
             SOUND_CLICK,
         })
        audioPlayer->load(sound);

    // Init rng
    std::srand(std::time(nullptr));

    // Init static variables
    Application::currentFocus = nullptr;
    Application::title        = windowTitle;

    // Init yoga
    YGConfig* defaultConfig       = YGConfigGetDefault();
    defaultConfig->setUseWebDefaults(true);
    using namespace facebook;

    facebook::yoga::Event::subscribe([](const YGNode& node, facebook::yoga::Event::Type eventType, facebook::yoga::Event::Data eventData)
        {
        View* view = (View*)node.getContext();

        if (!view)
            return;

        if (eventType == facebook::yoga::Event::NodeLayout)
            view->onLayout(); });

    // Load fonts and setup fallbacks
    Application::platform->getFontLoader()->loadFonts();

    // Register built-in XML views
    Application::registerBuiltInXMLViews();

    Application::getWindowCreationDoneEvent()->fire();
}

bool Application::mainLoop()
{
    return Application::platform->runLoop(internalMainLoop);
}

bool Application::internalMainLoop()
{
    static int s_loopCount = 0;
    s_loopCount++;
    if (s_loopCount <= 3) util::logLine("brls: internalMainLoop START frame=" + std::to_string(s_loopCount));

    Application::updateFPS();
    Application::frameStartTime = getCPUTimeUsec();
    Application::setActiveEvent(false);

    // Main loop callback
    if (s_loopCount <= 3) util::logLine("brls: before mainLoopIteration");
    if (!Application::platform->mainLoopIteration() || Application::quitRequested)
    {
        Application::getWindowShouldCloseEvent()->fire();
        Application::exit();
        return false;
    }

    // Mouse and touch
    if (s_loopCount <= 3) util::logLine("brls: before processInput");
    Application::processInput();

    // Animations
#ifndef SIMPLE_HIGHLIGHT
    if (s_loopCount <= 3) util::logLine("brls: before updateHighlightAnimation");
    updateHighlightAnimation();
#endif
    if (s_loopCount <= 3) util::logLine("brls: before updateTickings");
    Ticking::updateTickings();

    // Render
    if (s_loopCount <= 3) util::logLine("brls: before frame");
    Application::frame();

    // Run sync functions
    if (s_loopCount <= 3) util::logLine("brls: before performSyncTasks");
    Threading::performSyncTasks();

    // Trigger RunLoop subscribers
    if (s_loopCount <= 3) util::logLine("brls: before runLoopEvent");
    runLoopEvent.fire();
    if (s_loopCount <= 3) util::logLine("brls: internalMainLoop END frame=" + std::to_string(s_loopCount));

    // Free views deletion pool.
    // A view deletion might insert other views to deletionPool: take the pool
    // out first, so those land in a fresh pool (freed next frame) instead of
    // being pushed into the deque this loop is walking.
    std::deque<View*> pool;
    pool.swap(Application::deletionPool);
    std::deque<View*> undeletedViews;
    for (auto view : pool)
    {
        if (!view->isPtrLocked())
        {
            delete view;
        }
        else
        {
            undeletedViews.push_back(view);
            brls::Logger::verbose("Application: will delete view: {}", view->describe());
        }
    }
    Application::deletionPool.insert(Application::deletionPool.end(), undeletedViews.begin(), undeletedViews.end());

    // Free activities deletion pool
    if (!Application::activityDeletionPool.empty())
    {
        for (auto activity : Application::activityDeletionPool)
            delete activity;
        Application::activityDeletionPool.clear();
    }

    if (Application::limitedFrameTime > 0)
    {
        Time deltaTime = getCPUTimeUsec() - frameStartTime;
        Time interval  = Application::limitedFrameTime - deltaTime;
        if (interval > 0)
        {
            std::this_thread::sleep_for(std::chrono::microseconds(interval));
        }
    }

    return true;
}

void Application::updateFPS()
{
    static Time start = getCPUTimeUsec();
    static size_t index = 0;

    index++;
    // update FPS every second
    if (Application::frameStartTime - start > 1000000) {
        Application::globalFPS = index;
        start = Application::frameStartTime;
        index = 0;
    }
}

const ControllerState& Application::getControllerState()
{
    return controllerState;
}

void Application::processInput()
{
    static ControllerState oldControllerState = {};

    // Input
    std::vector<RawTouchState> rawTouch;
    RawMouseState rawMouse;

    InputManager* inputManager = Application::platform->getInputManager();
    inputManager->runloopStart();
    inputManager->updateTouchStates(&rawTouch);
    inputManager->updateMouseStates(&rawMouse);
    inputManager->updateUnifiedControllerState(&controllerState);

    if (isSwapInputKeys())
    {
        bool swapKeys[ControllerButton::_BUTTON_MAX];
        for (int i = 0; i < ControllerButton::_BUTTON_MAX; i++)
            swapKeys[i] = controllerState.buttons[InputManager::mapControllerState((ControllerButton)i)];

        for (int i = 0; i < ControllerButton::_BUTTON_MAX; i++)
            controllerState.buttons[i] = swapKeys[i];
    }

    if (Application::inputInterceptor && Application::inputInterceptor(controllerState, rawTouch, rawMouse))
    {
        rawTouch.clear();
        rawMouse = {};
        currentTouchState.clear();
        currentMouseState = {};
        oldControllerState = controllerState;
        for (size_t i = 0; i < watchedKeys.size(); i++)
            oldWatchedKeys[i] = watchedKeys[i];
        return;
    }

    std::vector<TouchState> touchState;
    for (auto& i : rawTouch)
    {
        auto old = std::find_if(std::begin(currentTouchState), std::end(currentTouchState), [rawTouch, &i](TouchState touch)
            { return touch.fingerId == i.fingerId; });

        if (old != std::end(currentTouchState))
        {
            touchState.push_back(InputManager::computeTouchState(i, *old));
        }
        else
        {
            TouchState state;
            state.fingerId = i.fingerId;
            touchState.push_back(InputManager::computeTouchState(i, state));
        }
    }

    for (auto& i : currentTouchState)
    {
        if (i.phase == TouchPhase::NONE)
            continue;

        auto old = std::find_if(std::begin(rawTouch), std::end(rawTouch), [&i](RawTouchState touch)
            { return touch.fingerId == i.fingerId; });

        if (old == std::end(rawTouch))
        {
            touchState.push_back(InputManager::computeTouchState(RawTouchState(), i));
        }
    }

    for (auto& i : touchState)
    {
        if (i.phase == TouchPhase::NONE)
        {
            i.view = nullptr;
            break;
        }
        else if (!i.view || i.phase == TouchPhase::START)
        {
            Point position = i.position;
            Application::setInputType(InputType::TOUCH);
            Application::setDrawCoursor(false);

            // Search for first responder, which will be the root of recognition tree
            if (!Application::activitiesStack.empty())
                i.view = Application::activitiesStack[Application::activitiesStack.size() - 1]
                             ->getContentView()
                             ->hitTest(position);
        }

        if (i.view && i.phase != TouchPhase::NONE)
        {
            Sound sound = i.view->gestureRecognizerRequest(i, MouseState(), i.view);
            float pitch = 1;
            if (sound == SOUND_TOUCH)
            {
                // Play touch sound with random pitch
                pitch = (rand() % 10) / 10.0f + 1.0f;
            }
            Application::getAudioPlayer()->play(sound, pitch);
        }
    }
    currentTouchState = touchState;

    MouseState mouseState = InputManager::computeMouseState(rawMouse, currentMouseState);

    if (mouseState.offset.x != 0 || mouseState.offset.y != 0 || mouseState.scroll.x != 0 || mouseState.scroll.y != 0 || mouseState.leftButton != TouchPhase::NONE || mouseState.middleButton != TouchPhase::NONE || mouseState.rightButton != TouchPhase::NONE)
    {
        Application::setInputType(InputType::TOUCH);
        Application::setDrawCoursor(true);
    }

    if (mouseState.scroll.x == 0 && mouseState.scroll.y == 0 && mouseState.leftButton == TouchPhase::NONE && mouseState.middleButton == TouchPhase::NONE && mouseState.rightButton == TouchPhase::NONE)
        mouseState.view = nullptr;
    else if (mouseState.view == nullptr)
    {
        Point position = mouseState.position;

        // Search for first responder, which will be the root of recognition tree
        if (!Application::activitiesStack.empty())
            mouseState.view = Application::activitiesStack[Application::activitiesStack.size() - 1]
                                  ->getContentView()
                                  ->hitTest(position);
    }
    currentMouseState = mouseState;

    if (mouseState.view)
    {
        Sound sound = mouseState.view->gestureRecognizerRequest(TouchState(), mouseState, mouseState.view);
        float pitch = 1;
        if (sound == SOUND_TOUCH)
        {
            // Play touch sound with random pitch
            pitch = (rand() % 10) / 10.0f + 1.0f;
        }
        Application::getAudioPlayer()->play(sound, pitch);
    }

    // Trigger controller events
    bool repeating                  = false;
    Time cpuTime = getCPUTimeUsec();

    // Replay a press that came in during a screen transition
    if (bufferedButton >= 0 && blockInputsTokens == 0)
    {
        int button     = bufferedButton;
        bufferedButton = -1;
        if (cpuTime - bufferedButtonTime <= BUFFERED_PRESS_MAX_AGE)
            Application::onControllerButtonPressed((enum ControllerButton)button, false);
    }

    for (int i = 0; i < _BUTTON_MAX; i++)
    {
        if (controllerState.buttons[i])
        {
            if (!oldControllerState.buttons[i])
            {
                buttonPressStart[i]                    = cpuTime;
                controllerState.repeatingButtonStop[i] = cpuTime + BUTTOM_REPEAT_TRIGGER;
                Application::onControllerButtonPressed((enum ControllerButton)i, false);
                continue;
            }

            repeating = controllerState.repeatingButtonStop[i] > 0 && cpuTime > controllerState.repeatingButtonStop[i];
            if (!repeating)
                continue;

            Time interval = isNavigationButton((ControllerButton)i)
                ? navRepeatInterval(cpuTime - buttonPressStart[i])
                : BUTTON_REPEAT_DELAY;

            // Advance from the scheduled time, not from "now": a fixed cadence
            // instead of one rounded up to whole frames. After a long frame
            // restart the cadence rather than firing several repeats at once.
            Time next = controllerState.repeatingButtonStop[i] + interval;
            if (next <= cpuTime)
                next = cpuTime + interval;
            controllerState.repeatingButtonStop[i] = next;

            if (isNavigationButton((ControllerButton)i))
                navigationRepeatIntervalMs = interval / 1000.0f;

            Application::onControllerButtonPressed((enum ControllerButton)i, true);
        }
        else
        {
            controllerState.repeatingButtonStop[i] = 0;
        }
    }

    // Held navigation ends as soon as no direction is held anymore
    if (navigationRepeating)
    {
        bool held = false;
        for (int i = 0; i < _BUTTON_MAX; i++)
            if (controllerState.buttons[i] && isNavigationButton((ControllerButton)i))
                held = true;
        if (!held)
            navigationRepeating = false;
    }

    oldControllerState = controllerState;

    // Trigger keyboard events
    const bool ctrlPressed  = inputManager->getKeyboardKeyState(BRLS_KBD_KEY_LEFT_CONTROL) || inputManager->getKeyboardKeyState(BRLS_KBD_KEY_RIGHT_CONTROL);
    const bool altPressed   = inputManager->getKeyboardKeyState(BRLS_KBD_KEY_LEFT_ALT) || inputManager->getKeyboardKeyState(BRLS_KBD_KEY_RIGHT_ALT);
    const bool shiftPressed = inputManager->getKeyboardKeyState(BRLS_KBD_KEY_LEFT_SHIFT) || inputManager->getKeyboardKeyState(BRLS_KBD_KEY_RIGHT_SHIFT);
    const bool metaPressed  = inputManager->getKeyboardKeyState(BRLS_KBD_KEY_LEFT_SUPER) || inputManager->getKeyboardKeyState(BRLS_KBD_KEY_RIGHT_SUPER);
    for (size_t i = 0; i < watchedKeys.size(); i++)
    {
        auto& watchedKey    = watchedKeys[i];
        auto& oldWatchedKey = oldWatchedKeys[i];

        const BrlsKeyboardScancode scancode = watchedKey.getScancode();
        if (scancode == BRLS_KBD_KEY_UNKNOWN)
        {
            continue;
        }

        watchedKey.pressed = inputManager->getKeyboardKeyState(scancode);
        if (static_cast<bool>(watchedKey.getModifiers() & BRLS_KBD_MODIFIER_SHIFT) != shiftPressed ||
            static_cast<bool>(watchedKey.getModifiers() & BRLS_KBD_MODIFIER_CTRL) != ctrlPressed ||
            static_cast<bool>(watchedKey.getModifiers() & BRLS_KBD_MODIFIER_ALT) != altPressed ||
            static_cast<bool>(watchedKey.getModifiers() & BRLS_KBD_MODIFIER_META) != metaPressed)
        {
            // If the key is pressed but the modifiers are not, unpressed it
            watchedKey.pressed = false;
        }

        if (watchedKey.pressed)
        {
            repeating = watchedKey.repeatingStop > 0 && cpuTime > watchedKey.repeatingStop;

            if (repeating)
                watchedKey.repeatingStop = cpuTime + BUTTON_REPEAT_DELAY;

            if (!oldWatchedKey.pressed)
                watchedKey.repeatingStop = cpuTime + BUTTOM_REPEAT_TRIGGER;

            if (!oldWatchedKey.pressed || repeating)
                onKeyboardPressed(watchedKey.key, repeating);
        }
        else
        {
            watchedKey.repeatingStop = 0;
        }

        oldWatchedKeys[i] = watchedKeys[i];
    }
}

void Application::addToWatchedKeys(const BrlsKeyCombination key)
{
    if (key.code == BRLS_KBD_KEY_UNKNOWN)
        return;
    if (watchedKeysMap.count(key) == 0 || watchedKeysMap[key] <= 0)
    {
        watchedKeysMap[key] = 0;
        watchedKeys.emplace_back(key);
        oldWatchedKeys.emplace_back(key);
    }
    watchedKeysMap[key] = watchedKeysMap[key] + 1;
}

void Application::removeWatchedKeys(const BrlsKeyCombination key)
{
    if (key.code == BRLS_KBD_KEY_UNKNOWN)
        return;
    if (watchedKeysMap.count(key) == 0 || watchedKeysMap[key] <= 0)
    {
        // Key is not watched, nothing to do
        return;
    }
    watchedKeysMap[key] = watchedKeysMap[key] - 1;
    if (watchedKeysMap[key] > 0)
    {
        // Key is still watched, nothing to do
        return;
    }

    // Key is not watched anymore, remove it from the lists
    for (auto it = watchedKeys.begin(); it != watchedKeys.end(); ++it)
    {
        if (it->key == key)
        {
            watchedKeys.erase(it);
            break;
        }
    }
    for (auto it = oldWatchedKeys.begin(); it != oldWatchedKeys.end(); ++it)
    {
        if (it->key == key)
        {
            oldWatchedKeys.erase(it);
            break;
        }
    }
}

Platform* Application::getPlatform()
{
    return Application::platform;
}

AudioPlayer* Application::getAudioPlayer()
{
    return Application::platform->getAudioPlayer();
}

void Application::quit()
{
    util::logLine("Application::quit() CALLED!");
#if defined(_WIN32)
    void* stack[16];
    typedef unsigned short (WINAPI *CSBT)(unsigned long, unsigned long, void**, unsigned long*);
    HMODULE hK32 = GetModuleHandleA("kernel32.dll");
    if (hK32) {
        CSBT pCSBT = (CSBT)GetProcAddress(hK32, "RtlCaptureStackBackTrace");
        if (pCSBT) {
            uintptr_t base = (uintptr_t)GetModuleHandleA(NULL);
            unsigned short frames = pCSBT(0, 16, stack, NULL);
            for (unsigned short i = 0; i < frames; ++i) {
                char b[128];
                std::snprintf(b, sizeof(b), "  quit frame [%02u] 0x%llx (offset: 0x%llx)",
                              (unsigned)i, (unsigned long long)stack[i],
                              (unsigned long long)((uintptr_t)stack[i] - base));
                util::logLine(b);
            }
        }
    }
#endif
    Application::quitRequested = true;
}

void Application::navigate(FocusDirection direction, bool repeating)
{
    // Dismiss if repeating the same
    if (repeating && Application::repetitionOldFocus == Application::currentFocus)
        return;

    Application::repetitionOldFocus = Application::currentFocus;
    Application::navigationRepeating = repeating;

    // Dismiss navigation if input type was changed
    if (Application::setInputType(InputType::GAMEPAD))
        return;

    if (!Application::currentFocus && !Application::activitiesStack.empty())
    {
        View* contentView = Application::activitiesStack.back()->getContentView();
        if (contentView)
            Application::giveFocus(contentView->getDefaultFocus());
    }

    View* currentFocus = Application::currentFocus;

    // Do nothing if there is no current focus
    if (!currentFocus)
        return;

    View* nextFocus = nullptr;

    // Handle custom navigation routes
    // By View ptr
    if (currentFocus->hasCustomNavigationRouteByPtr(direction))
    {
        nextFocus = currentFocus->getCustomNavigationRoutePtr(direction);

        if (!nextFocus)
            Logger::warning("Tried to follow a navigation route that leads to a nullptr view! (from=\"{}\", direction={})", currentFocus->describe(), std::to_string((int)direction));
    }
    // By ID
    else if (currentFocus->hasCustomNavigationRouteById(direction))
    {
        std::string id = currentFocus->getCustomNavigationRouteId(direction);
        nextFocus      = currentFocus->getNearestView(id);

        if (!nextFocus)
            Logger::warning("Tried to follow a navigation route that leads to an unknown view ID! (from=\"{}\", direction={}, targetId=\"{}\")", currentFocus->describe(), std::to_string((int)direction), id);
    }
    // Do nothing if current focus doesn't have a parent
    // (in which case there is nothing to traverse)
    else if (currentFocus->hasParent())
    {
        // Get next view to focus by traversing the views tree upwards
        nextFocus = currentFocus->getNextFocus(direction, currentFocus);
    }

    // No view to focus at the end of traversal: wiggle and return
    if (!nextFocus)
    {
        Application::getAudioPlayer()->play(SOUND_FOCUS_ERROR);
        Application::currentFocus->shakeHighlight(direction);
        return;
    }

    // If new focus not the same as now, play sound and give it focus
    if (nextFocus->getDefaultFocus() && Application::getCurrentFocus() != nextFocus->getDefaultFocus() && nextFocus->getVisibility() == Visibility::VISIBLE)
    {
        enum Sound focusSound = nextFocus->getFocusSound();
        Application::getAudioPlayer()->play(focusSound);
        Application::giveFocus(nextFocus);
    }
    else
    {
        Application::currentFocus->shakeHighlight(direction);
    }
}

void Application::onControllerButtonPressed(enum ControllerButton button, bool repeating)
{
    if (Application::blockInputsTokens != 0)
    {
        // A fresh press during a screen transition is kept and replayed by
        // processInput once the transition ends, so quick B/A presses are not
        // swallowed. Repeats of held buttons are simply dropped.
        if (!repeating)
        {
            Application::bufferedButton     = (int)button;
            Application::bufferedButtonTime = getCPUTimeUsec();
        }
        return;
    }

    // Actions
    if (Application::handleAction(ACTION_GAMEPAD, button, repeating))
        return;

    // Navigation
    // Only navigate if the button hasn't been consumed by an action
    // (allows overriding DPAD buttons using actions)
    switch (button)
    {
        case BUTTON_NAV_DOWN:
            Application::navigate(FocusDirection::DOWN, repeating);
            return;
        case BUTTON_NAV_UP:
            Application::navigate(FocusDirection::UP, repeating);
            return;
        case BUTTON_NAV_LEFT:
            Application::navigate(FocusDirection::LEFT, repeating);
            return;
        case BUTTON_NAV_RIGHT:
            Application::navigate(FocusDirection::RIGHT, repeating);
            return;
        default:
            break;
    }

    // Only play the error sound if no action applied
    Application::getAudioPlayer()->play(SOUND_CLICK_ERROR);
}

void Application::onKeyboardPressed(BrlsKeyCombination key, bool repeating)
{
    Application::handleAction(ACTION_KEYBOARD, key, repeating);
}

bool Application::setInputType(InputType type)
{
    if (type == Application::inputType)
        return false;

    Application::inputType = type;
    globalInputTypeChangeEvent.fire(type);

    if (type == InputType::GAMEPAD)
    {
        Application::setDrawCoursor(false);
        if (!Application::currentFocus && !Application::activitiesStack.empty())
        {
            View* contentView = Application::activitiesStack.back()->getContentView();
            if (contentView)
                Application::giveFocus(contentView->getDefaultFocus());
        }
        if (Application::currentFocus)
            Application::currentFocus->onFocusGained();
    }

    return true;
}

View* Application::getCurrentFocus()
{
    return Application::currentFocus;
}

void Application::setAutomaticDeactivation(bool value)
{
    Application::deactivatedBehavior = value;
}

bool Application::getAutomaticDeactivation()
{
    return Application::deactivatedBehavior;
}

bool Application::hasActiveEvent()
{
#ifdef __SWITCH__
    // Switch does not support waiting for events
    return true;
#else
    if (!Application::deactivatedBehavior || activeEvent || Application::frameStartTime - lastActiveTime < Application::deactivatedTime)
        return true;
    return false;
#endif
}

void Application::setActiveEvent(bool value)
{
#ifndef __SWITCH__
    Application::activeEvent = value;
    if (value)
    {
        lastActiveTime = getCPUTimeUsec();
    }
#endif
}

void Application::setDeactivatedTime(int millisecond)
{
    Application::deactivatedTime = millisecond * 1000;
}

void Application::setDeactivatedFPS(int value)
{
    Application::deactivatedFPS = value;
}

int Application::getDeactivatedFPS()
{
    return Application::deactivatedFPS;
}

double Application::getDeactivatedFrameTime()
{
    return 1.0 / Application::deactivatedFPS;
}

bool Application::handleAction(const ActionType type, const int button, const bool repeating)
{
    // Dismiss if input type was changed
    if (type == ACTION_GAMEPAD && button == BUTTON_A && setInputType(InputType::GAMEPAD))
        return false;

    if (Application::activitiesStack.empty())
        return false;

    View* hintParent = Application::currentFocus;
    std::set<int> consumedButtons;

    if (!hintParent)
        hintParent = Application::activitiesStack[Application::activitiesStack.size() - 1]->getContentView();

    while (hintParent)
    {
        for (auto& action : hintParent->getActions())
        {
            if (action->getType() != type)
                continue;

            if (action->getButton() != button)
                continue;

            if (consumedButtons.find(action->getButton()) != consumedButtons.end())
                continue;

            if (action->isAvailable() && (!repeating || action->isAllowRepeating()))
            {
                if (action->getActionListener()(hintParent))
                {
                    setInputType(InputType::GAMEPAD);
                    if (type == ACTION_GAMEPAD && button == BUTTON_A)
                        hintParent->playClickAnimation();

                    getAudioPlayer()->play(action->getSound());

                    consumedButtons.insert(action->getButton());
                    return true;
                }
            }
        }

        hintParent = hintParent->getParent();
    }

    return !consumedButtons.empty();
}

void Application::frame()
{
    static int s_fc = 0;
    s_fc++;
    if (s_fc <= 3) util::logLine("brls: frame() enter #" + std::to_string(s_fc));

    VideoContext* videoContext = Application::platform->getVideoContext();

    // Frame context
    FrameContext frameContext = FrameContext();

    frameContext.pixelRatio = (float)Application::windowWidth / (float)Application::windowHeight;
    frameContext.vg         = Application::getNVGContext();
    frameContext.fontStash  = &Application::fontStash;
    frameContext.theme      = Application::getTheme();

    // Begin frame and clear
    if (s_fc <= 3) util::logLine("brls: frame() before beginFrame");
    videoContext->beginFrame();
    if (s_fc <= 3) util::logLine("brls: frame() before clear");
    videoContext->clear(Application::getTheme().getColor("brls/clear"));
    float scaleFactor = videoContext->getScaleFactor();

    if (s_fc <= 3) util::logLine("brls: frame() before nvgBeginFrame");
    nvgBeginFrame(frameContext.vg, Application::windowWidth, Application::windowHeight, scaleFactor);
    nvgScale(frameContext.vg, Application::windowScale, Application::windowScale);

    // Global Wallpaper background for all activities and windows
    if (s_globalWallpaperReload) {
        if (s_globalWallpaperImage > 0) {
            nvgDeleteImage(frameContext.vg, s_globalWallpaperImage);
            s_globalWallpaperImage = 0;
        }
        std::string path = s_globalWallpaperPath;
        if (path.empty()) {
            path = std::string(BRLS_RESOURCES) + "img/dashboard_bg.jpg";
        }

        if (s_globalWallpaperBlur > 0) {
            int w = 0, h = 0, n = 0;
            unsigned char* data = stbi_load(path.c_str(), &w, &h, &n, 4);
            if (!data && path != (std::string(BRLS_RESOURCES) + "img/dashboard_bg.jpg")) {
                std::string fallback = std::string(BRLS_RESOURCES) + "img/dashboard_bg.jpg";
                data = stbi_load(fallback.c_str(), &w, &h, &n, 4);
            }
            if (data && w > 0 && h > 0) {
                fastStackBlurRGBA(data, w, h, s_globalWallpaperBlur);
                s_globalWallpaperImage = nvgCreateImageRGBA(frameContext.vg, w, h, 0, data);
                stbi_image_free(data);
            }
        }

        if (s_globalWallpaperImage <= 0) {
            s_globalWallpaperImage = nvgCreateImage(frameContext.vg, path.c_str(), 0);
            if (s_globalWallpaperImage <= 0 && path != (std::string(BRLS_RESOURCES) + "img/dashboard_bg.jpg")) {
                s_globalWallpaperImage = nvgCreateImage(frameContext.vg, (std::string(BRLS_RESOURCES) + "img/dashboard_bg.jpg").c_str(), 0);
            }
        }
        s_globalWallpaperReload = false;
        util::logLine("brls: loaded globalBgImage=" + std::to_string(s_globalWallpaperImage) + " from " + path + " (blur=" + std::to_string(s_globalWallpaperBlur) + ")");
    }

    if (s_globalWallpaperImage > 0) {
        NVGpaint bgPaint = nvgImagePattern(frameContext.vg, 0.0f, 0.0f, 1280.0f, 720.0f, 0.0f, s_globalWallpaperImage, 1.0f);
        nvgBeginPath(frameContext.vg);
        nvgRect(frameContext.vg, 0.0f, 0.0f, 1280.0f, 720.0f);
        nvgFillPaint(frameContext.vg, bgPaint);
        nvgFill(frameContext.vg);
    }

    // Auto-dimming: dim the background for readability on both main menu and sub-activities
    bool isSubActivity = (Application::activitiesStack.size() > 1);
    bool isLight = (Application::getPlatform() && Application::getPlatform()->getThemeVariant() == ThemeVariant::LIGHT);

    if (isLight) {
        // In Light theme, maintain crisp Nintendo Switch brightness without dark murky veil
        float lightDim = isSubActivity ? 0.04f : (s_globalWallpaperMainMenuDim * 0.25f);
        if (s_globalWallpaperDimming > 0.0f) lightDim = s_globalWallpaperDimming * 0.25f;
        if (lightDim > 0.0f) {
            nvgBeginPath(frameContext.vg);
            nvgRect(frameContext.vg, 0.0f, 0.0f, 1280.0f, 720.0f);
            nvgFillColor(frameContext.vg, nvgRGBAf(0.85f, 0.88f, 0.92f, lightDim));
            nvgFill(frameContext.vg);
        }
    } else {
        float subActivityDim = std::clamp(0.35f + s_globalWallpaperMainMenuDim * 0.75f, 0.0f, 0.90f);
        float defaultDim = isSubActivity ? subActivityDim : s_globalWallpaperMainMenuDim;
        float dimAlpha = (s_globalWallpaperDimming > 0.0f) ? s_globalWallpaperDimming : defaultDim;
        if (dimAlpha > 0.0f) {
            nvgBeginPath(frameContext.vg);
            nvgRect(frameContext.vg, 0.0f, 0.0f, 1280.0f, 720.0f);
            nvgFillColor(frameContext.vg, nvgRGBAf(0.05f, 0.07f, 0.11f, dimAlpha));
            nvgFill(frameContext.vg);
        }
    }

    std::vector<View*> viewsToDraw;

    // Draw all activities in the stack
    // until we find one that's not translucent
    for (size_t i = 0; i < Application::activitiesStack.size(); i++)
    {
        Activity* activity = Application::activitiesStack[Application::activitiesStack.size() - 1 - i];

        View* view = activity->getContentView();
        if (view)
            viewsToDraw.push_back(view);

        if (!activity->isTranslucent())
            break;
    }

    if (s_fc <= 3) util::logLine("brls: frame() before drawing views (count=" + std::to_string(viewsToDraw.size()) + ")");
    for (size_t i = 0; i < viewsToDraw.size(); i++)
    {
        View* view = viewsToDraw[viewsToDraw.size() - 1 - i];
        if (s_fc <= 3) util::logLine("brls: frame() drawing view #" + std::to_string(i) + " " + view->describe());
        view->frame(&frameContext);
    }
    if (s_fc <= 3) util::logLine("brls: frame() after drawing views");

    if (currentFocus && Application::getInputType() != InputType::TOUCH)
    {
        if (s_fc <= 3) util::logLine("brls: frame() before highlight for " + currentFocus->describe());
        currentFocus->frameHighlight(&frameContext);
    }

    // Notifications
    if (s_fc <= 3) util::logLine("brls: frame() before notificationManager->frame");
    Application::notificationManager->frame(&frameContext);

    if (isDrawCursor())
    {
        getPlatform()->getInputManager()->drawCursor(frameContext.vg);
    }

    if (debuggingViewEnabled)
    {
        if (!debugLayer)
            debugLayer = new DebugLayer();

        debugLayer->frame(&frameContext);
    }

    // End frame
    nvgResetTransform(Application::getNVGContext()); // scale
    if (s_fc <= 3) util::logLine("brls: frame() before nvgEndFrame");
    nvgEndFrame(Application::getNVGContext());

    if (s_fc <= 3) util::logLine("brls: frame() before videoContext->endFrame");
    Application::platform->getVideoContext()->endFrame();
    if (s_fc <= 3) util::logLine("brls: frame() after videoContext->endFrame");
}

void Application::exit()
{

    exitEvent.fire();
    Logger::info("Exiting...");

    Application::clear();

    // Free views deletion pool
    for (auto view : Application::deletionPool)
        delete view;

    Application::deletionPool.clear();

    for (auto activity : Application::activityDeletionPool)
        delete activity;

    Application::activityDeletionPool.clear();

    ThreadPool::shutdownGlobal();
    Threading::stop();

    exitDoneEvent.fire();

    delete Application::notificationManager;
    delete Application::platform;
}

void Application::setGlobalQuit(bool enabled)
{
    Application::globalQuitEnabled = enabled;
    for (auto it = Application::activitiesStack.begin(); it != Application::activitiesStack.end(); ++it)
    {
        if (enabled)
            Application::gloablQuitIdentifier = (*it)->registerExitAction();
        else
            (*it)->unregisterAction(Application::gloablQuitIdentifier);
    }
}

void Application::setFPSStatus(bool enabled)
{
    Application::globalFPSToggleEnabled = enabled;
    if (!enabled)
        Application::globalFPS = 60;
}

bool Application::getFPSStatus()
{
    return Application::globalFPSToggleEnabled;
}

size_t Application::getFPS()
{
    return Application::globalFPS;
}

void Application::setLimitedFPS(size_t fps)
{
    Application::limitedFrameTime = fps == 0 ? 0 : 1000000.0f / fps;
}

void Application::setSwapInterval(int interval)
{
    Application::platform->getVideoContext()->setSwapInterval(interval);
}

void Application::notify(const std::string& text)
{
    Application::notificationManager->notify(text);
}

void Application::clearNotifications()
{
    if (Application::notificationManager)
        Application::notificationManager->clear();
}

void Application::giveFocus(View* view)
{
    View* oldFocus = Application::currentFocus;
    View* newFocus = view ? view->getDefaultFocus() : nullptr;

    if (oldFocus != newFocus)
    {
        // Within one screen the highlight moves with the focus at the
        // brightness it already had (a new screen still fades it in)
        float carriedHighlight = 0.0f;
        if (oldFocus && newFocus && oldFocus->getParentActivity() == newFocus->getParentActivity())
            carriedHighlight = oldFocus->getHighlightAlpha();

        if (oldFocus)
            oldFocus->onFocusLost();

        Application::currentFocus = newFocus;
        Application::globalFocusChangeEvent.fire(newFocus);

        if (newFocus)
        {
            newFocus->onFocusGained();
            if (carriedHighlight > 0.0f && Application::currentFocus == newFocus)
                newFocus->continueHighlightFrom(carriedHighlight);
            if (Logger::getLogLevel() >= LogLevel::LOG_DEBUG)
                Logger::debug("Giving focus to {}", newFocus->describe());
        }

        Application::globalHintsUpdateEvent.fire();
    }
}

bool Application::popActivity(TransitionAnimation animation, std::function<void(void)> cb, bool free)
{
    if (Application::activitiesStack.size() <= 1) // never pop the first activity
        return false;

    Application::blockInputs();

    Activity* last = Application::activitiesStack[Application::activitiesStack.size() - 1];
    last->willDisappear(true);

    last->setInFadeAnimation(true);

    bool fade = animation == TransitionAnimation::FADE;

    Activity* toShow = nullptr;
    // Animate the old activity immediately
    if (Application::activitiesStack.size() > 1)
    {
        toShow = Application::activitiesStack[Application::activitiesStack.size() - 2];
        toShow->hide([]() {}, false, 0);
        toShow->onResume();
        toShow->show([]() {}, false, 0);
    }

    // Focus
    if (!Application::focusStack.empty())
    {
        View* newFocus = Application::focusStack[Application::focusStack.size() - 1];

        if (newFocus && (!toShow || newFocus->getParentActivity() == toShow))
        {
            Logger::debug("Giving focus to {}, and removing it from the focus stack", newFocus->describe());
            Application::giveFocus(newFocus);
        }
        else if (toShow)
        {
            Application::giveFocus(toShow->getContentView());
        }

        Application::focusStack.pop_back();
    }

    // Hide animation (and show previous activity, if any)
    last->hide([last, cb, free]()
        {
        // last is not always the top of the stack, for example, during the animation, another activity is pushed
        for (auto i = activitiesStack.begin(); i != activitiesStack.end(); ++i) {
            if ( *i == last ) {
                Application::activitiesStack.erase(i);
                break;
            }
        }
        cb();
        brls::Logger::debug("Start delete top activity");
        if(free) Application::addToActivityFreeQueue(last);
        brls::Logger::debug("Top activity deferred for deletion");

        Application::unblockInputs(); },
        fade, last->getShowAnimationDuration(animation));

    return true;
}

std::vector<Activity*> Application::getActivitiesStack()
{
    return activitiesStack;
}

void Application::pushActivity(Activity* activity, TransitionAnimation animation)
{
    Application::blockInputs();

    // Focus
    if (!Application::activitiesStack.empty() && Application::currentFocus != nullptr)
    {
        Logger::debug("Pushing {} to the focus stack", Application::currentFocus->describe());
        Application::focusStack.push_back(Application::currentFocus);
    }

    // Create the activity content view
    activity->setContentView(activity->createContentView());
    activity->onContentAvailable();
    activity->resizeToFitWindow();

    if (!Application::activitiesStack.empty())
    {
        Activity* last = Application::activitiesStack[Application::activitiesStack.size() - 1];
        last->onPause();
    }

    bool fadeIn = animation == TransitionAnimation::FADE || animation == TransitionAnimation::SLIDE_LEFT || animation == TransitionAnimation::SLIDE_RIGHT; // wait for the old activity animation to be done before showing the new one?

    if (Application::globalQuitEnabled)
        Application::gloablQuitIdentifier = activity->registerExitAction();

    // Layout and prepare activity
    activity->willAppear(true);
    Application::giveFocus(activity->getDefaultFocus());

    if (!fadeIn) // No animations
    {
        brls::Logger::debug("push activity to the stack");
        Application::activitiesStack.push_back(activity);
        Application::unblockInputs();
    }
    else
    {
        activity->hide([]() {}, false, 0);

        brls::Logger::debug("push activity to the stack");
        Application::activitiesStack.push_back(activity);
        float duration = activity->getShowAnimationDuration(animation);
        activity->show([]()
            { Application::unblockInputs(); },
            duration > 0, duration);
    }
}

void Application::clear()
{
    for (Activity* activity : Application::activitiesStack)
    {
        activity->willDisappear(true);
        delete activity;
    }

    Application::activitiesStack.clear();

    for (auto activity : Application::activityDeletionPool)
        delete activity;
    Application::activityDeletionPool.clear();
}

Theme Application::getTheme()
{
    if (Application::getThemeVariant() == ThemeVariant::LIGHT)
        return Theme::getLightTheme();
    else
        return Theme::getDarkTheme();
}

ThemeVariant Application::getThemeVariant()
{
    return Application::platform->getThemeVariant();
}

ImeManager* Application::getImeManager()
{
    return Application::platform->getImeManager();
}

std::string Application::getLocale()
{
    return Application::getPlatform()->getLocale();
}

void Application::setLocale(const std::string& locale)
{
    if (Application::platform)
        Application::platform->setLocale(locale);
    reloadTranslations(locale);
}

void Application::setGlobalWallpaper(const std::string& path)
{
    if (s_globalWallpaperPath != path)
    {
        s_globalWallpaperPath = path;
        s_globalWallpaperReload = true;
    }
}

void Application::setGlobalWallpaperDimming(float alpha)
{
    s_globalWallpaperDimming = alpha;
}

void Application::setGlobalWallpaperBlur(int blurRadius)
{
    if (s_globalWallpaperBlur != blurRadius)
    {
        s_globalWallpaperBlur = blurRadius;
        s_globalWallpaperReload = true;
    }
}

void Application::setGlobalWallpaperMainMenuDim(float alpha)
{
    s_globalWallpaperMainMenuDim = alpha;
}

void Application::addToFreeQueue(View* view)
{
    // The pool is not sorted: binary_search missed views already queued, and
    // such a view was deleted twice (crash in free() a frame later).
    if (std::find(deletionPool.cbegin(), deletionPool.cend(), view) != deletionPool.cend())
    {
        util::logLine("brls: view queued for deletion twice, skipped: " + view->describe());
        uiwd::logCurrentStack("double-free");
        return;
    }

    brls::Logger::verbose("Application::addToFreeQueue {}", view->describe());

    Application::deletionPool.push_back(view);
}

void Application::addToActivityFreeQueue(Activity* activity)
{
    if (!activity)
        return;

    if (std::find(activityDeletionPool.begin(), activityDeletionPool.end(), activity) != activityDeletionPool.end())
        return;

    brls::Logger::verbose("Application::addToActivityFreeQueue {}", (void*)activity);

    Application::activityDeletionPool.push_back(activity);
}

void Application::tryDeinitFirstResponder(View* view)
{
    if (!view)
        return;

    if (repetitionOldFocus == view)
        repetitionOldFocus = nullptr;

    for (View*& stackedFocus : focusStack)
    {
        if (stackedFocus == view)
            stackedFocus = nullptr;
    }

    // Interrupt current gestures if presented
    for (size_t i = 0; i < currentTouchState.size(); i++)
    {
        if (currentTouchState[i].view == view)
        {
            currentTouchState[i].view->interruptGestures(false);
            currentTouchState[i].view = nullptr;
        }
    }

    if (currentMouseState.view == view)
    {
        currentMouseState.view->interruptGestures(false);
        currentMouseState.view = nullptr;
    }
}

bool Application::loadFontFromFile(std::string fontName, std::string filePath)
{
    int handle = nvgCreateFont(Application::getNVGContext(), fontName.c_str(), filePath.c_str());

    if (handle == FONT_INVALID)
    {
        Logger::warning("Could not load the font \"{}\"", fontName);
        return false;
    }

    Application::fontStash[fontName] = handle;
    return true;
}

bool Application::loadFontFromMemory(std::string fontName, void* address, size_t size, bool freeData)
{
    int handle = nvgCreateFontMem(Application::getNVGContext(), fontName.c_str(), (unsigned char*)address, size, freeData);

    if (handle == FONT_INVALID)
    {
        Logger::warning("Could not load the font \"{}\"", fontName);
        return false;
    }

    Application::fontStash[fontName] = handle;
    return true;
}

void Application::crash(std::string text)
{
    // To be implemented
}

void Application::blockInputs(bool muteSounds)
{
    Application::muteSounds |= muteSounds;
    Application::blockInputsTokens += 1;
    getGlobalHintsUpdateEvent()->fire();
    Logger::debug("Adding an inputs block token (tokens={})", Application::blockInputsTokens);
}

void Application::unblockInputs()
{
    if (Application::blockInputsTokens > 0)
        Application::blockInputsTokens -= 1;

    if (Application::blockInputsTokens <= 0)
        muteSounds = false;

    getGlobalHintsUpdateEvent()->fire();
    Logger::debug("Removing an inputs block token (tokens={})", Application::blockInputsTokens);
}

bool Application::isInputBlocks()
{
    return Application::blockInputsTokens > 0;
}

void Application::setInputInterceptor(InputInterceptor interceptor)
{
    Application::inputInterceptor = std::move(interceptor);
}

void Application::setSwapInputKeys(bool swap)
{
    swapInputKeys = swap;
    getGlobalHintsUpdateEvent()->fire();
}

NVGcontext* Application::getNVGContext()
{
    return Application::platform->getVideoContext()->getNVGContext();
}

void Application::setCommonFooter(std::string footer)
{
    Application::commonFooter = footer;
}

std::string* Application::getCommonFooter()
{
    return &Application::commonFooter;
}

void Application::setMaximumUIScale(float scale)
{
    Application::maximumUIScale = scale > 0.0f ? scale : 0.0f;
}

float Application::getMaximumUIScale()
{
    return Application::maximumUIScale;
}

void Application::setWindowSize(int width, int height)
{
    Application::windowWidth  = width;
    Application::windowHeight = height;

    // Rescale UI
    float uncappedWindowScale = (float)width / (float)ORIGINAL_WINDOW_WIDTH;
    bool uiScaleIsCapped = Application::maximumUIScale > 0.0f
        && uncappedWindowScale > Application::maximumUIScale;

    Application::windowScale  = uiScaleIsCapped ? Application::maximumUIScale : uncappedWindowScale;
    Application::contentWidth  = std::ceil((float)width / Application::windowScale);
    Application::contentHeight = std::ceil((float)height / Application::windowScale);

    for (Activity* activity : Application::activitiesStack)
        activity->onWindowSizeChanged();

    brls::Application::setActiveEvent(true);
}

void Application::onWindowResized(int width, int height)
{
    // Trigger event when Window size is stable
    static size_t iter = 0;
    brls::cancelDelay(iter);
    iter = brls::delay(100, [width, height]()
        {
            Application::setWindowSize(width, height);
            Application::getWindowSizeChangedEvent()->fire();

            Logger::info("Window size changed to {}x{}, content size: {}x{} windowScale: {}",
                width, height, contentWidth, contentHeight, Application::windowScale);
            brls::Logger::info("scale factor: {}",
                Application::getPlatform()->getVideoContext()->getScaleFactor());
        });
}

void Application::setWindowPosition(int x, int y)
{
    Application::windowXPos = x;
    Application::windowYPos = y;
}

void Application::onWindowReposition(int x, int y)
{
    static size_t iter = 0;
    brls::cancelDelay(iter);
    iter = brls::delay(500, [x, y]()
        {
            Logger::info("Window position changed to {}x{}", x, y);
            Application::setWindowPosition(x, y); });
}

std::string Application::getTitle()
{
    return Application::title;
}

GenericEvent* Application::getGlobalFocusChangeEvent()
{
    return &Application::globalFocusChangeEvent;
}

VoidEvent* Application::getGlobalHintsUpdateEvent()
{
    return &Application::globalHintsUpdateEvent;
}

Event<InputType>* Application::getGlobalInputTypeChangeEvent()
{
    return &Application::globalInputTypeChangeEvent;
}

VoidEvent* Application::getRunLoopEvent()
{
    return &Application::runLoopEvent;
}

VoidEvent* Application::getExitEvent()
{
    return &Application::exitEvent;
}

VoidEvent* Application::getExitDoneEvent()
{
    return &Application::exitDoneEvent;
}

VoidEvent* Application::getWindowSizeChangedEvent()
{
    return &Application::windowSizeChangedEvent;
}

VoidEvent* Application::getWindowCreationDoneEvent()
{
    return &Application::windowCreationDoneEvent;
}

VoidEvent* Application::getWindowShouldCloseEvent()
{
    return &Application::windowShouldCloseEvent;
}

Event<bool>* Application::getWindowFocusChangedEvent()
{
    return &Application::windowFocusChangedEvent;
}

int Application::getFont(std::string fontName)
{
    if (Application::fontStash.count(fontName) == 0)
        return FONT_INVALID;

    return Application::fontStash[fontName];
}

int Application::getDefaultFont()
{
    static int regular = FONT_INVALID;
    if (regular == FONT_INVALID)
        regular = Application::getFont(FONT_REGULAR);
    return regular;
}

bool Application::XMLViewsRegisterContains(std::string name)
{
    return Application::xmlViewsRegister.count(name) > 0;
}

XMLViewCreator Application::getXMLViewCreator(std::string name)
{
    return Application::xmlViewsRegister[name];
}

void Application::registerBuiltInXMLViews()
{
    Application::registerXMLView("brls:Box", Box::create);
    Application::registerXMLView("brls:Rectangle", Rectangle::create);
    Application::registerXMLView("brls:AppletFrame", AppletFrame::create);
    Application::registerXMLView("brls:Label", Label::create);
    Application::registerXMLView("brls:TabFrame", TabFrame::create);
    Application::registerXMLView("brls:Sidebar", Sidebar::create);
    Application::registerXMLView("brls:Header", Header::create);
    Application::registerXMLView("brls:ScrollingFrame", ScrollingFrame::create);
    Application::registerXMLView("brls:HScrollingFrame", HScrollingFrame::create);
    Application::registerXMLView("brls:RecyclerFrame", RecyclerFrame::create);
    Application::registerXMLView("brls:Image", Image::create);
    Application::registerXMLView("brls:Padding", Padding::create);
    Application::registerXMLView("brls:Button", Button::create);
    Application::registerXMLView("brls:CheckBox", CheckBox::create);
    Application::registerXMLView("brls:Hints", Hints::create);
    Application::registerXMLView("brls:Slider", Slider::create);
    Application::registerXMLView("brls:BottomBar", BottomBar::create);
    Application::registerXMLView("brls:ProgressSpinner", ProgressSpinner::create);

    // Cells
    Application::registerXMLView("brls:DetailCell", DetailCell::create);
    Application::registerXMLView("brls:RadioCell", RadioCell::create);
    Application::registerXMLView("brls:BooleanCell", BooleanCell::create);
    Application::registerXMLView("brls:SelectorCell", SelectorCell::create);
    Application::registerXMLView("brls:InputCell", InputCell::create);
    Application::registerXMLView("brls:InputNumericCell", InputNumericCell::create);
    Application::registerXMLView("brls:SliderCell", SliderCell::create);

    // Widgets
    Application::registerXMLView("brls:Account", AccountWidget::create);
    Application::registerXMLView("brls:Battery", BatteryWidget::create);
    Application::registerXMLView("brls:Wireless", WirelessWidget::create);
}

void Application::registerXMLView(std::string name, XMLViewCreator creator)
{
    Application::xmlViewsRegister[name] = creator;
}

} // namespace brls
