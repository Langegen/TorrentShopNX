"""Run the actual handoff UI methods against an in-memory Borealis stand-in."""
import os
from pathlib import Path
import subprocess
import tempfile

source = Path(__file__).resolve().parents[1] / "source"
detail = (source / "ui/GameDetailView.cpp").read_text()
picker = (source / "ui/FileSelectView.cpp").read_text()


def methods(text, owner, *names):
    result = []
    for name in names:
        start = text.index(owner + "::" + name + "(")
        start = text.rindex("\n", 0, start) + 1
        result.append(text[start:text.index("\n}", start) + 2].replace(owner + "::", ""))
    return "\n".join(result)


def binding(text, button):
    click = text.index(button + "->registerClickAction(")
    check = text.index("download::hbp::whenReceiverChecked(")
    return (text[click:text.index("\n        });", click) + 12] + "\n" +
            text[check:text.index("\n        });", check) + 12])


code = r'''
#include "download/hbp_update_handoff.hpp"
#include <atomic>
#include <cassert>
#include <cstdio>
#include <functional>
#include <memory>
#define __SWITCH__ 1
namespace download::hbp {
bool ready = false;
std::function<void(bool)> pending;
bool receiverAvailable() { return ready; }
void whenReceiverChecked(std::function<void(bool)> cb) {
    if (ready) cb(true);
    else pending = cb;
}
}
namespace brls {
enum FocusDirection { UP, DOWN, LEFT, RIGHT };
enum Visibility { GONE, VISIBLE };
enum TransitionAnimation { NONE };
struct View {
    Visibility show = VISIBLE;
    float alpha = 1;
    View *parent = nullptr, *to[4]{};
    std::function<bool(View*)> click;
    View* getParent() { return parent; }
    Visibility getVisibility() { return show; }
    void setVisibility(Visibility v) { show = v; }
    void setAlpha(float a) { alpha = a; }
    void setCustomNavigationRoute(FocusDirection d, View* target) { to[d] = target; }
    void registerClickAction(std::function<bool(View*)> cb) { assert(!click); click = cb; }
};
using Button = View;
struct Activity {
    void onPause() {}
    void onResume() {}
    void willDisappear(bool) {}
};
struct Application {
    static inline View* focus = nullptr;
    static inline int pushes = 0, pops = 0;
    static View* getCurrentFocus() { return focus; }
    static void giveFocus(View* v) { assert(v && v->show == VISIBLE); focus = v; }
    static void notify(const char*) {}
    static void popActivity(TransitionAnimation, std::function<void()> cb) { ++pops; cb(); }
    template<class T> static void pushActivity(T* p) { ++pushes; delete p; }
};
std::vector<std::function<void()>> deferred;
void sync(std::function<void()> cb) { deferred.push_back(cb); }
void flush() { auto tasks = std::move(deferred); deferred.clear(); for (auto& cb : tasks) cb(); }
}
using namespace brls;
using namespace download::hbp;
struct Bind {
    Button button;
    Button* getView() { return &button; }
    Button* operator->() { return &button; }
    operator Button*() { return &button; }
};
struct Game { std::string title_id, topic_id, title; };
struct FileSelectView {
    FileSelectView(Game, const char*, bool raw, bool prefer, uint64_t context) {
        assert(raw && prefer && context == 7);
    }
};
struct Detail : Activity {
    Bind btnDownload, btnFavorite, btnVersion, btnHbpDetail, btnQr, btnModCd, btnModKit,
         scroll, screenshotsScroll, firstScr_;
    bool paused_ = false, handoffCandidate_ = true;
    auto static constexpr handoffContext_ = 7;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    Game game_;
    @DETAIL@
    bool scrollAllowed(View* currentFocus) {
        View* targetScroll_ = scroll;
        @SCOPE@
        return ancestor;
    }
    void bind() { @DETAIL_BIND@ }
};
const char* operator""_i18n(const char* s, size_t) { return s; }
std::string cleanTitle(std::string s) { return s; }
bool isPcGame(const Game&) { return false; }
namespace util {
constexpr uint64_t kFat32MaxFileSize = 0xffffffff;
struct Component { std::string label, cleanName; int type = 1; };
Component classifyDownloadComponent(std::string, std::string) { return {}; }
}
namespace ui {
struct DownloadsView {};
struct DownloadManager {
    int calls = 0;
    static DownloadManager& instance() { static DownloadManager d; return d; }
    void addDownload(Game game, std::vector<int> files, int index, std::string, std::string,
                     std::string group, std::string, std::string, std::string, int, uint64_t size,
                     bool raw, bool resume, std::optional<Candidate> patch) {
        assert(raw && !resume && files == std::vector<int>{3} && index == 3);
        assert(group == game.topic_id && patch && patch->app_id == game.title_id);
        assert(patch->version == 65536 && size == 123);
        ++calls;
    }
};
}
struct Picker : Activity {
    Bind btnDownload, btnToggleAll, btnHbpUpdate, chipAuto, noInstallToggleRow, resumeToggleRow;
    bool paused_ = false, handoffCandidate_ = true, handoffQueued_ = false;
    bool sdFat32_ = true, sdOk_ = true;
    int64_t sdFree_ = 1000;
    std::shared_ptr<std::atomic<bool>> alive_flag_ = std::make_shared<std::atomic<bool>>(true);
    enum class LeftState { Loading, Error, List };
    LeftState leftState_ = LeftState::Loading;
    Game game_;
    bool isFolderHierarchyMode() const { return false; }
    struct File { int index; int64_t size; std::string name; };
    std::vector<File> files_{{3,123,"Patch [0100000000002800][v65536].nsz"},
                             {6,5,"Base [0100000000002000][v0].nsp"}};
    std::vector<bool> selected_{true,false};
    std::vector<std::string> handoffAppIds_{"0100000000002000"};
    std::string handoffContextId_;
    @FILES@
    void bind() { @FILES_BIND@ }
};
int main() {
    Detail d;
    View nested, dialog;
    nested.parent = d.screenshotsScroll;
    d.screenshotsScroll->parent = d.scroll;
    assert(d.scrollAllowed(&nested) && d.scrollAllowed(d.scroll) && !d.scrollAllowed(&dialog));
    assert(!d.scrollAllowed(d.btnDownload) && !d.scrollAllowed(d.btnQr) && !d.scrollAllowed(nullptr));
    for (int flags = 15; flags >= 0; --flags) {
        d.btnHbpDetail->show = flags & 1 ? VISIBLE : GONE;
        d.btnVersion->show = flags & 2 ? VISIBLE : GONE;
        d.btnModCd->show = flags & 4 ? VISIBLE : GONE;
        d.btnModKit->show = flags & 8 ? VISIBLE : GONE;
        d.updateNavigationRoutes();
        View* last = d.btnDownload;
        for (View* v : {d.btnHbpDetail.getView(), d.btnVersion.getView(), d.btnFavorite.getView(),
                        d.btnModCd.getView(), d.btnModKit.getView()}) {
            assert(!d.scrollAllowed(v));
            if (v->show == GONE) continue;
            assert(last->to[DOWN] == v && v->to[UP] == last);
            if (v != d.btnFavorite) assert(v->to[RIGHT] == d.scroll);
            last = v;
        }
        assert(!last->to[DOWN] && d.btnQr->to[LEFT] == d.btnFavorite && d.btnFavorite->to[RIGHT] == d.btnQr);
        assert(d.btnQr->to[UP] == d.btnFavorite->to[UP] && d.btnQr->to[DOWN] == d.btnFavorite->to[DOWN]);
        assert(d.btnQr->to[RIGHT] == d.scroll && d.scroll->to[LEFT] == d.btnDownload);
        assert(d.screenshotsScroll->to[LEFT] == d.btnDownload && d.firstScr_->to[LEFT] == d.btnDownload);
    }
    d.bind();
    pending(false);
    assert(d.btnHbpDetail->show == GONE);
    Application::focus = d.btnQr;
    ready = true;
    pending(true);
    pending(true);
    assert(d.btnDownload->to[DOWN] == d.btnHbpDetail && Application::focus == d.btnQr);
    d.btnHbpDetail->click(nullptr);
    d.onPause();
    Application::focus = &dialog;
    ready = false;
    pending(false);
    d.btnHbpDetail->click(nullptr);
    assert(Application::focus == &dialog && Application::pushes == 1);
    d.onResume();
    Application::focus = d.btnHbpDetail;
    flush();
    assert(d.btnHbpDetail->show == GONE && Application::focus == d.btnDownload);
    d.willDisappear(true);
    pending(true);
    assert(d.btnHbpDetail->show == GONE);

    Picker p;
    p.btnHbpUpdate->show = GONE;
    p.updateHandoffActionRoutes();
    ready = true;
    p.bind(); // synchronous cache hit during loading
    assert(p.btnHbpUpdate->show == GONE && p.btnDownload->to[DOWN] == p.btnToggleAll);
    p.leftState_ = Picker::LeftState::Error;
    p.updateHandoffButton(true);
    assert(p.btnHbpUpdate->show == GONE);
    p.leftState_ = Picker::LeftState::List;
    View row;
    p.bindRightPanelLeftRoute(&row);
    for (bool on : {false, true, false, true}) {
        p.updateHandoffButton(on);
        assert(p.btnDownload->to[DOWN] == (on ? p.btnHbpUpdate : p.btnToggleAll));
        assert(p.btnToggleAll->to[UP] == (on ? p.btnHbpUpdate : p.btnDownload));
        if (on) assert(p.btnHbpUpdate->to[UP] == p.btnDownload && p.btnHbpUpdate->to[DOWN] == p.btnToggleAll);
        assert(p.btnHbpUpdate->to[LEFT] == &row);
    }
    p.bindRightPanelLeftRoute(nullptr);
    assert(!p.btnHbpUpdate->to[LEFT]);
    p.onPause();
    p.btnHbpUpdate->click(nullptr);
    p.onResume();
    Application::focus = p.btnHbpUpdate;
    flush();
    ready = false;
    p.btnHbpUpdate->click(nullptr);
    assert(Application::focus == p.btnDownload && p.btnHbpUpdate->show == GONE);
    ready = true;
    p.selected_[1] = true;
    p.updateHandoffButton(true);
    assert(p.btnHbpUpdate->alpha < 1);
    p.queueHbpUpdate();
    p.selected_[1] = false;
    p.handoffContextId_ = "0100000000004000";
    p.queueHbpUpdate();
    p.handoffContextId_.clear();
    p.sdFree_ = 10;
    p.queueHbpUpdate();
    p.sdFree_ = 1000;
    p.updateHandoffButton(true);
    assert(ui::DownloadManager::instance().calls == 0 && p.btnHbpUpdate->alpha == 1);
    p.btnHbpUpdate->click(nullptr);
    p.btnHbpUpdate->click(nullptr);
    flush();
    assert(ui::DownloadManager::instance().calls == 1 && Application::pops == 1 && Application::pushes == 2);
    ready = false;
    Picker gone;
    gone.btnHbpUpdate->show = GONE;
    gone.leftState_ = Picker::LeftState::List;
    gone.bind();
    gone.willDisappear(true);
    pending(true);
    assert(gone.btnHbpUpdate->show == GONE);
    puts("PASS 16 detail combinations, nested focus, picker routes, receiver lifecycle and single download-only submission");
}
'''

common = ("onPause", "onResume", "willDisappear", "updateHandoffButton")
code = code.replace("@DETAIL@", methods(detail, "GameDetailView", *common, "updateNavigationRoutes"))
code = code.replace("@FILES@", methods(picker, "FileSelectView", *common, "bindRightPanelLeftRoute",
                                      "updateHandoffActionRoutes", "hbpMatchedAppId", "hbpSelection", "queueHbpUpdate"))
code = code.replace("@DETAIL_BIND@", binding(detail, "btnHbpDetail"))
code = code.replace("@FILES_BIND@", binding(picker, "btnHbpUpdate"))
code = code.replace("@SCOPE@", detail[detail.index("auto* ancestor = currentFocus;"):detail.index("if (ancestor) {")])
with tempfile.TemporaryDirectory() as temp:
    exe = Path(temp) / "test"
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Werror",
                    "-I", str(source), "-x", "c++", "-", "-o", str(exe)], input=code, text=True, check=True)
    subprocess.run([exe], cwd=temp, check=True)
