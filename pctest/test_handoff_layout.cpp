// Layout the real XML with the bundled Yoga. Label heights are estimates;
// no renderer, fonts or console are needed.
#include <tinyxml2.h>
#include <yoga/Yoga.h>
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

using Node = YGNodeRef;
using Element = tinyxml2::XMLElement;
using std::string;

static float top(Node n) {
    float y = 0;
    for (; n; n = YGNodeGetOwner(n)) y += YGNodeLayoutGetTop(n);
    return y;
}
static float height(Node n) { return YGNodeLayoutGetHeight(n); }
static float width(Node n) { return YGNodeLayoutGetWidth(n); }
static float bottom(Node n) { return top(n) + height(n); }
static float right(Node n) { return YGNodeLayoutGetLeft(n) + width(n); }
static bool visible(Node n) { return YGNodeStyleGetDisplay(n) != YGDisplayNone; }

struct Screen {
    Node root = YGNodeNew();
    std::map<string, Node> ids;
    float scale;

    Screen(const char* file, float fontScale) : scale(fontScale) {
        tinyxml2::XMLDocument doc;
        if (doc.LoadFile(file) != tinyxml2::XML_SUCCESS) {
            std::fprintf(stderr, "Can't load %s: %s\n", file, doc.ErrorStr());
            std::abort();
        }
        const auto* frame = doc.RootElement();
        assert(frame->BoolAttribute("headerHidden") && !frame->BoolAttribute("footerHidden"));
        YGNodeStyleSetFlexDirection(root, YGFlexDirectionColumn);
        build(frame->FirstChildElement(), root);
        auto footer = ids["footer"] = YGNodeNew();
        YGNodeStyleSetHeight(footer, 73);
        YGNodeStyleSetMinHeight(footer, 73);
        YGNodeInsertChild(root, footer, 1);
    }
    ~Screen() { YGNodeFreeRecursive(root); }
    Node operator[](const string& id) const { return ids.at(id); }
    void show(const string& id, bool on) {
        YGNodeStyleSetDisplay(ids.at(id), on ? YGDisplayFlex : YGDisplayNone);
    }
    void layout() {
        YGNodeCalculateLayout(root, 1280, 720, YGDirectionLTR);
        assert(top(ids.at("footer")) == 647);
    }

    void build(const Element* e, Node parent) {
        Node n = YGNodeNew();
        YGNodeInsertChild(parent, n, YGNodeGetChildCount(parent));
        string tag = e->Name(), id = e->Attribute("id") ? e->Attribute("id") : "";
        if (!id.empty()) {
            assert(!ids.count(id));
            ids[id] = n;
        }
        if (id == "btnHbpDetail" || id == "btnHbpUpdate") {
            assert(e->Attribute("text", "@i18n/app/hbp_handoff/stage"));
            assert(e->BoolAttribute("singleLine") && e->Attribute("visibility", "gone"));
        }
        YGNodeStyleSetFlexDirection(n, YGFlexDirectionRow);
        // Borealis applies attributes in source order. A dimension setter
        // also sets the corresponding minimum, even for percentage values.
        for (auto* a = e->FirstAttribute(); a; a = a->Next()) {
            string k = a->Name(), v = a->Value();
            float x = std::strtof(v.c_str(), nullptr);
            if (k == "width" && v != "auto") {
                if (v.back() == '%') { YGNodeStyleSetWidthPercent(n,x); YGNodeStyleSetMinWidthPercent(n,x); }
                else { YGNodeStyleSetWidth(n,x); YGNodeStyleSetMinWidth(n,x); }
            }
            if (k == "height" && v != "auto") {
                if (v.back() == '%') { YGNodeStyleSetHeightPercent(n,x); YGNodeStyleSetMinHeightPercent(n,x); }
                else { YGNodeStyleSetHeight(n,x); YGNodeStyleSetMinHeight(n,x); }
            }
            if (k == "minHeight") YGNodeStyleSetMinHeight(n,x);
            if (k == "minWidth") YGNodeStyleSetMinWidth(n,x);
            if (k == "aspectRatio") YGNodeStyleSetAspectRatio(n,x);
            if (k == "grow") YGNodeStyleSetFlexGrow(n,x);
            if (k == "shrink") YGNodeStyleSetFlexShrink(n,x);
            if (k == "visibility" && v == "gone") YGNodeStyleSetDisplay(n,YGDisplayNone);
            if (k == "axis" && v == "column") YGNodeStyleSetFlexDirection(n,YGFlexDirectionColumn);
            if (k == "alignItems" && v == "center") YGNodeStyleSetAlignItems(n,YGAlignCenter);
            if (k == "justifyContent" && v == "center") YGNodeStyleSetJustifyContent(n,YGJustifyCenter);
            if (k == "justifyContent" && v == "spaceBetween") YGNodeStyleSetJustifyContent(n,YGJustifySpaceBetween);
            if (k == "padding") YGNodeStyleSetPadding(n,YGEdgeAll,x);
            for (auto side : {YGEdgeLeft,YGEdgeTop,YGEdgeRight,YGEdgeBottom}) {
                const char* edge[] = {"Left","Top","Right","Bottom"};
                if (k == string("padding") + edge[side]) YGNodeStyleSetPadding(n,side,x);
                if (k == string("margin") + edge[side]) YGNodeStyleSetMargin(n,side,x);
            }
        }
        if (tag == "brls:ScrollingFrame") return;
        if (tag == "brls:Image") {
            // A loaded image has an intrinsic size; it must stay in its frame.
            YGNodeSetMeasureFunc(n, [](Node, float w, YGMeasureMode wm, float h, YGMeasureMode hm) {
                return YGSize{wm == YGMeasureModeUndefined ? 560.f : w,
                              hm == YGMeasureModeUndefined ? 780.f : h};
            });
            YGNodeSetNodeType(n, YGNodeTypeDefault);
        }
        if (tag == "brls:Label") {
            float px = e->FloatAttribute("fontSize", 20);
            float h = std::ceil(px * (px <= 18 ? scale : 1.f) * 1.20f *
                                e->FloatAttribute("lineHeight", 1) * e->IntAttribute("maxLines", 1));
            YGNodeStyleSetHeight(n, h);
            YGNodeStyleSetMinHeight(n, h);
        }
        for (auto* child = e->FirstChildElement(); child; child = child->NextSiblingElement())
            build(child, n);
    }
};

int main() {
    YGConfigSetUseWebDefaults(YGConfigGetDefault(), true);
    Screen detail("resources/xml/game_detail_view.xml", 1);
    int detailCount = 0, pickerCount = 0;
    // Reuse the same nodes as checks arrive in either order, then hide them.
    for (int flags : {0,1,3,7,5,2,6,4,8,0}) {
        detail.show("btnHbpDetail", flags & 1);
        detail.show("btnModCd", flags & 2);
        detail.show("btnModKit", flags & 4);
        detail.show("btnVersion", flags & 8);
        detail.layout();
        Node cover = detail["coverFrame"], fav = detail["btnFavorite"], qr = detail["btnQr"];
        float last = bottom(cover);
        for (const char* id : {"btnDownload","btnHbpDetail","btnVersion","btnFavorite","btnModCd","btnModKit"}) {
            if (!visible(detail[id])) continue;
            assert(top(detail[id]) - last >= 8 && height(detail[id]) >= 42);
            last = bottom(detail[id]);
        }
        assert(last <= 612 && height(fav) == 42 && height(qr) == 42 && top(fav) == top(qr));
        assert(YGNodeLayoutGetLeft(qr) >= right(fav) + 8 && right(qr) <= 280);
        assert(top(cover) == 35 && std::abs(YGNodeLayoutGetLeft(cover) + right(cover) - 280) <= 1);
        assert(height(cover) >= 290 && height(cover) <= 390);
        if (!flags) assert(height(cover) == 390);
        assert(std::abs(width(cover) - height(cover) * 280 / 390) <= 1);
        assert(height(cover) == height(detail["cover"]) && width(cover) == width(detail["cover"]));
        ++detailCount;
    }
    for (float scale : {1.f, 1.15f, 1.3f}) {
        Screen picker("resources/xml/file_select_view.xml", scale);
        for (bool error : {false, true}) {
            picker.show("loadingStateBox", !error);
            picker.show("errorStateBox", error);
            picker.layout();
            assert(!visible(picker["btnHbpUpdate"]) && bottom(picker["btnToggleAll"]) <= 627);
            if (error) assert(bottom(picker["btnRetry"]) <= bottom(picker["leftPanel"]) - 8);
            ++pickerCount;
        }
        picker.show("loadingStateBox", false);
        picker.show("errorStateBox", false);
        picker.show("fileListScroll", true);
        for (int flags = 0; flags < 16; ++flags) {
            bool noInstall = flags & 1, hbp = flags & 2, unpacked = flags & 4, usb = flags & 8;
            if (noInstall && unpacked) continue;
            picker.show("chipUsb", usb);
            picker.show("resumeToggleRow", !noInstall);
            picker.show("unpackedSizeText", unpacked);
            picker.show("btnHbpUpdate", hbp);
            picker.layout();
            float last = bottom(picker["secondarySpaceText"]);
            for (const char* id : {"btnDownload","btnHbpUpdate","btnToggleAll"}) {
                if (!visible(picker[id])) continue;
                assert(top(picker[id]) - last >= 3 && height(picker[id]) >= 42);
                last = bottom(picker[id]);
            }
            assert(bottom(picker["rightPanel"]) - last >= 8 && last <= 627);
            if (usb) {
                assert(YGNodeLayoutGetLeft(picker["chipUsb"]) >= right(picker["chipNand"]));
                assert(right(picker["chipUsb"]) <= width(picker["storageChipsRow"]));
            }
            assert(bottom(picker["selectedCaption"]) <= top(picker["totalSizeText"]));
            assert(bottom(picker["summaryDivider"]) <= top(picker["storageCaption"]));
            if (!noInstall) {
                assert(bottom(picker["noInstallToggleRow"]) <= top(picker["resumeLabel"]));
                assert(bottom(picker["resumeDescription"]) <= top(picker["storageBarSlot"]));
            }
            ++pickerCount;
        }
        // PC and folder-based targets have a path instead of install controls.
        for (const char* id : {"btnHbpUpdate","unpackedSizeText","storageChipsRow","noInstallToggleRow","resumeToggleRow"})
            picker.show(id, false);
        picker.show("targetPathBox", true);
        for (bool folders : {false, true}) {
            picker.show("breadcrumbBar", folders);
            picker.layout();
            assert(!folders || bottom(picker["breadcrumbBar"]) < top(picker["fileListScroll"]));
            assert(bottom(picker["targetPathBox"]) < top(picker["storageBarSlot"]));
            assert(bottom(picker["secondarySpaceText"]) < top(picker["btnDownload"]));
            assert(bottom(picker["btnToggleAll"]) <= 627);
            ++pickerCount;
        }
    }
    std::printf("PASS %d detail states, %d picker states at 3 font scales\n", detailCount, pickerCount);
}
