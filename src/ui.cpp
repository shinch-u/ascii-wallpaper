#include "app.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwctype>

namespace {
const COLORREF kBg = RGB(9, 13, 18);
const COLORREF kPanel = RGB(16, 23, 31);
const COLORREF kCard = RGB(19, 28, 38);
const COLORREF kCardHover = RGB(23, 35, 47);
const COLORREF kBorder = RGB(33, 47, 61);
const COLORREF kText = RGB(233, 241, 243);
const COLORREF kSub = RGB(143, 161, 176);
const COLORREF kMuted = RGB(92, 111, 126);
const COLORREF kAccent = RGB(112, 226, 151);
const COLORREF kAccentInk = RGB(6, 24, 15);
const COLORREF kAmber = RGB(242, 184, 107);
const COLORREF kRed = RGB(255, 126, 126);
const COLORREF kTrack = RGB(35, 50, 64);

HFONT makeUiFont(int pixelHeight, int weight, const wchar_t* face) {
    return CreateFontW(-std::max(1, pixelHeight), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
}

void fillSolid(HDC dc, const RECT& rc, COLORREF color) {
    HBRUSH br = CreateSolidBrush(color);
    FillRect(dc, &rc, br);
    DeleteObject(br);
}

void fillRound(HDC dc, int l, int t, int r, int b, int radius, COLORREF fill, COLORREF border = CLR_INVALID, int borderWidth = 1) {
    HBRUSH br = fill == CLR_INVALID ? (HBRUSH)GetStockObject(NULL_BRUSH) : CreateSolidBrush(fill);
    HPEN pen = border == CLR_INVALID ? (HPEN)GetStockObject(NULL_PEN) : CreatePen(PS_SOLID, std::max(1, borderWidth), border);
    HGDIOBJ oldBr = SelectObject(dc, br);
    HGDIOBJ oldPen = SelectObject(dc, pen);
    RoundRect(dc, l, t, r, b, radius * 2, radius * 2);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBr);
    if (fill != CLR_INVALID) DeleteObject(br);
    if (border != CLR_INVALID) DeleteObject(pen);
}

void fillCircle(HDC dc, int cx, int cy, int radius, COLORREF fill) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = (HPEN)GetStockObject(NULL_PEN);
    HGDIOBJ ob = SelectObject(dc, br);
    HGDIOBJ op = SelectObject(dc, pen);
    Ellipse(dc, cx - radius, cy - radius, cx + radius + 1, cy + radius + 1);
    SelectObject(dc, op);
    SelectObject(dc, ob);
    DeleteObject(br);
}

void drawLabel(HDC dc, HFONT font, COLORREF color, const std::wstring& text, RECT rc, UINT flags) {
    HGDIOBJ old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, text.c_str(), (int)text.size(), &rc, flags | DT_NOPREFIX);
    SelectObject(dc, old);
}

SIZE measureLabel(HDC dc, HFONT font, const std::wstring& text) {
    HGDIOBJ old = SelectObject(dc, font);
    SIZE s{};
    GetTextExtentPoint32W(dc, text.c_str(), (int)text.size(), &s);
    SelectObject(dc, old);
    return s;
}
} // namespace

void App::createFonts() {
    destroyFonts();
    fontTitle_ = makeUiFont(S(27), FW_BOLD, L"Segoe UI");
    fontHeading_ = makeUiFont(S(18), FW_SEMIBOLD, L"Segoe UI");
    fontCard_ = makeUiFont(S(14), FW_SEMIBOLD, L"Segoe UI");
    fontBody_ = makeUiFont(S(14), FW_NORMAL, L"Segoe UI");
    fontSmall_ = makeUiFont(S(12), FW_NORMAL, L"Segoe UI");
    fontTiny_ = makeUiFont(S(11), FW_NORMAL, L"Segoe UI");
    fontButton_ = makeUiFont(S(13), FW_SEMIBOLD, L"Segoe UI");
    fontLogo_ = makeUiFont(S(23), FW_BOLD, L"Consolas");
}

void App::destroyFonts() {
    HFONT* fonts[] = { &fontTitle_, &fontHeading_, &fontCard_, &fontBody_, &fontSmall_, &fontTiny_, &fontButton_, &fontLogo_, &fontPreview_ };
    for (HFONT* f : fonts) if (*f) { DeleteObject(*f); *f = nullptr; }
    previewFontSize_ = 0;
}

void App::addHit(const RECT& rc, int id) {
    HitRegion h; h.rc = rc; h.id = id;
    hits_.push_back(h);
}

int App::hitTest(int x, int y) const {
    for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
        if (x >= it->rc.left && x < it->rc.right && y >= it->rc.top && y < it->rc.bottom) return it->id;
    }
    return HitNone;
}

void App::paint(HDC target) {
    RECT cr{}; GetClientRect(hwnd_, &cr);
    int w = std::max(1, (int)(cr.right - cr.left)), h = std::max(1, (int)(cr.bottom - cr.top));
    HDC mem = CreateCompatibleDC(target);
    HBITMAP bmp = CreateCompatibleBitmap(target, w, h);
    HGDIOBJ oldBmp = SelectObject(mem, bmp);
    hits_.clear();
    drawUiFrame(mem);
    BitBlt(target, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
}

void App::drawUiFrame(HDC dc) {
    RECT full{ 0, 0, S(kClientW), S(kClientH) };
    fillSolid(dc, full, kBg);

    // brand mark
    RECT logo = SR(24, 20, 68, 64);
    fillRound(dc, logo.left, logo.top, logo.right, logo.bottom, S(14), RGB(18, 38, 32), RGB(48, 96, 71), S(1));
    RECT logoText = SR(24, 20, 68, 64);
    drawLabel(dc, fontLogo_, kAccent, L">_", logoText, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    RECT titleRc = SR(82, 13, 760, 47);
    drawLabel(dc, fontTitle_, kText, L"ASCII Обои", titleRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    RECT subRc = SR(84, 45, 800, 67);
    drawLabel(dc, fontSmall_, kSub, L"Видео и фото, собранные из символов, на вашем рабочем столе", subRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // status pill
    std::wstring st = statusText();
    SIZE ts = measureLabel(dc, fontButton_, st);
    int pillH = S(34);
    int pillW = std::max(S(168), (int)ts.cx + S(58));
    int pr = S(kClientW - 24), pl = pr - pillW, pt = S(26), pb = pt + pillH;
    COLORREF sc = statusColor();
    COLORREF pbg = RGB(21, 31, 42);
    if (sc == RGB(116, 227, 154)) pbg = RGB(15, 39, 30);
    else if (sc == RGB(242, 184, 107)) pbg = RGB(45, 34, 21);
    else if (sc == RGB(255, 126, 126)) pbg = RGB(47, 24, 28);
    fillRound(dc, pl, pt, pr, pb, pillH / 2, pbg, RGB(34, 52, 60), S(1));
    fillCircle(dc, pl + S(20), (pt + pb) / 2, S(4), sc);
    RECT stRc{ pl + S(32), pt, pr - S(12), pb };
    drawLabel(dc, fontButton_, sc, st, stRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    RECT leftPanel = SR(24, 92, 374, 740);
    RECT rightPanel = SR(392, 92, 1156, 740);
    fillRound(dc, leftPanel.left, leftPanel.top, leftPanel.right, leftPanel.bottom, S(16), kPanel, kBorder, S(1));
    fillRound(dc, rightPanel.left, rightPanel.top, rightPanel.right, rightPanel.bottom, S(16), kPanel, kBorder, S(1));
    drawLibrary(dc, leftPanel);
    drawDetails(dc, rightPanel);

    // footer
    RECT hint = SR(26, 747, 820, 772);
    drawLabel(dc, fontSmall_, kMuted, L"Закрытие окна оставляет обои работать в трее", hint, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    std::wstring autoLabel = L"Запускать при входе в Windows";
    SIZE asz = measureLabel(dc, fontSmall_, autoLabel);
    int box = S(18), gap = S(9);
    int ax = S(kClientW - 24) - box - gap - (int)asz.cx;
    int ay = S(751);
    bool on = state_.autostart;
    bool ah = hoverId_ == HitAutostart;
    fillRound(dc, ax, ay, ax + box, ay + box, S(5), on ? kAccent : RGB(19, 28, 38), on ? kAccent : (ah ? RGB(91, 123, 140) : RGB(59, 79, 95)), S(1));
    if (on) {
        HPEN pen = CreatePen(PS_SOLID, std::max(S(2), 1), kAccentInk);
        HGDIOBJ op = SelectObject(dc, pen);
        POINT pts[3] = { { ax + S(4), ay + S(9) }, { ax + S(8), ay + S(13) }, { ax + S(14), ay + S(5) } };
        Polyline(dc, pts, 3);
        SelectObject(dc, op);
        DeleteObject(pen);
    }
    RECT al{ ax + box + gap, ay - S(2), ax + box + gap + (int)asz.cx + S(2), ay + box + S(2) };
    drawLabel(dc, fontSmall_, ah ? kText : kSub, autoLabel, al, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    RECT ahit{ ax - S(8), ay - S(6), S(kClientW - 14), ay + box + S(6) };
    addHit(ahit, HitAutostart);
}

void App::drawButton(HDC dc, const RECT& rc, int id, const std::wstring& text, int style, bool enabled) {
    bool hover = enabled && hoverId_ == id;
    bool press = enabled && pressedId_ == id && hoverId_ == id;
    COLORREF fill, border = CLR_INVALID, ink;
    if (!enabled) {
        fill = RGB(17, 25, 34); border = RGB(29, 41, 53); ink = RGB(78, 96, 111);
    } else if (style == 1 || style == 3) {
        fill = press ? RGB(88, 198, 128) : (hover ? RGB(133, 240, 170) : kAccent);
        ink = kAccentInk;
    } else if (style == 2) {
        fill = press ? RGB(40, 23, 27) : (hover ? RGB(49, 27, 31) : RGB(22, 31, 42));
        border = hover ? RGB(127, 58, 67) : kBorder;
        ink = hover ? kRed : kSub;
    } else {
        fill = press ? RGB(20, 30, 42) : (hover ? RGB(28, 42, 56) : RGB(22, 32, 43));
        border = hover ? RGB(56, 80, 97) : kBorder;
        ink = enabled ? kText : kMuted;
    }
    fillRound(dc, rc.left, rc.top, rc.right, rc.bottom, S(9), fill, border, S(1));
    RECT tr = rc;
    tr.left += S(8); tr.right -= S(8);
    drawLabel(dc, fontButton_, ink, text, tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    if (enabled) addHit(rc, id);
}

void App::drawThumbnail(HDC dc, const RECT& area, const Thumbnail& thumb, bool image) {
    if (!thumb.valid()) {
        fillRound(dc, area.left, area.top, area.right, area.bottom, S(6), RGB(22, 32, 43), kBorder, S(1));
        RECT tr = area;
        drawLabel(dc, fontTiny_, kMuted, image ? L"ФОТО" : L"ВИДЕО", tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = thumb.width;
    bi.bmiHeader.biHeight = -thumb.height;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    int oldMode = SetStretchBltMode(dc, HALFTONE);
    StretchDIBits(dc, area.left, area.top, area.right - area.left, area.bottom - area.top, 0, 0, thumb.width, thumb.height,
                  thumb.bgra.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
    SetStretchBltMode(dc, oldMode);
}

void App::drawLibrary(HDC dc, const RECT& panel) {
    int L = panel.left, T = panel.top, R = panel.right, B = panel.bottom;
    std::wstring heading = L"Библиотека";
    RECT titleRc{ L + S(20), T + S(12), R - S(140), T + S(48) };
    drawLabel(dc, fontHeading_, kText, heading, titleRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SIZE hs = measureLabel(dc, fontHeading_, heading);
    int bx = L + S(20) + (int)hs.cx + S(10);
    RECT badge{ bx, T + S(22), bx + S(30), T + S(44) };
    fillRound(dc, badge.left, badge.top, badge.right, badge.bottom, S(11), RGB(25, 39, 51), CLR_INVALID);
    RECT badgeText = badge;
    drawLabel(dc, fontTiny_, kSub, std::to_wstring(state_.items.size()), badgeText, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    RECT addRc{ R - S(20) - S(122), T + S(16), R - S(20), T + S(50) };
    drawButton(dc, addRc, HitAdd, L"+ Добавить", 1, true);

    listViewport_ = RECT{ L + S(12), T + S(68), R - S(12), B - S(66) };
    int vw = listViewport_.right - listViewport_.left;
    int vh = listViewport_.bottom - listViewport_.top;
    int itemH = S(88), gap = S(8), pitch = itemH + gap;
    int n = (int)state_.items.size();
    int total = n > 0 ? n * itemH + (n - 1) * gap : 0;
    maxScroll_ = std::max(0, total - vh);
    scrollOffset_ = std::clamp(scrollOffset_, 0, maxScroll_);

    if (n == 0) {
        fillRound(dc, listViewport_.left, listViewport_.top, listViewport_.right, listViewport_.bottom, S(12), RGB(12, 19, 27), RGB(30, 44, 57), S(1));
        int cx = (listViewport_.left + listViewport_.right) / 2;
        int cy = (listViewport_.top + listViewport_.bottom) / 2;
        RECT art{ cx - S(120), cy - S(110), cx + S(120), cy - S(35) };
        drawLabel(dc, fontLogo_, RGB(67, 102, 90), L"Aa", art, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        RECT h1{ cx - S(140), cy - S(22), cx + S(140), cy + S(8) };
        drawLabel(dc, fontHeading_, kText, L"Пока пусто", h1, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        RECT h2{ cx - S(145), cy + S(16), cx + S(145), cy + S(74) };
        drawLabel(dc, fontSmall_, kSub, L"Перетащите видео или фото сюда\nили нажмите «Добавить»", h2, DT_CENTER | DT_TOP | DT_WORDBREAK);
        addHit(listViewport_, HitAdd);
    } else {
        int saved = SaveDC(dc);
        IntersectClipRect(dc, listViewport_.left, listViewport_.top, listViewport_.right, listViewport_.bottom);
        for (int i = 0; i < n; ++i) {
            int y = listViewport_.top + i * pitch - scrollOffset_;
            if (y + itemH <= listViewport_.top || y >= listViewport_.bottom) continue;
            const auto& it = state_.items[i];
            bool sel = i == state_.selected;
            bool hov = hoverId_ == HitListItem + i;
            int cl = L + S(12), cr = R - S(16);
            COLORREF fill = sel ? RGB(19, 40, 34) : (hov ? kCardHover : kCard);
            COLORREF brd = sel ? RGB(69, 144, 103) : (hov ? RGB(49, 68, 85) : RGB(29, 42, 55));
            fillRound(dc, cl, y, cr, y + itemH, S(10), fill, brd, S(1));
            RECT thumbRc{ cl + S(8), y + S(8), cl + S(136), y + S(80) };
            drawThumbnail(dc, thumbRc, thumbs_[i], it.isImage);
            int tx = cl + S(148), tright = cr - S(10);
            RECT nameRc{ tx, y + S(12), tright, y + S(34) };
            drawLabel(dc, fontCard_, kText, it.title, nameRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            std::wstring meta = it.isImage ? L"Фото" : L"Видео";
            if (it.width > 0 && it.height > 0) meta += format(L" · %d×%d", it.width, it.height);
            RECT metaRc{ tx, y + S(37), tright, y + S(56) };
            drawLabel(dc, fontSmall_, missing_[i] ? kRed : kSub, meta, metaRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            RECT thirdRc{ tx, y + S(59), tright, y + S(79) };
            if (missing_[i]) {
                drawLabel(dc, fontTiny_, kRed, L"Файл недоступен", thirdRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            } else if (state_.applied && state_.active == i) {
                fillCircle(dc, tx + S(4), y + S(69), S(3), kAccent);
                thirdRc.left += S(13);
                drawLabel(dc, fontTiny_, kAccent, L"На обоях", thirdRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            } else {
                std::wstring view = (it.mono ? L"Монохром" : L"Цветной") + format(L" · %d px", it.glyphSize);
                drawLabel(dc, fontTiny_, kMuted, view, thirdRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            }
            addHit(RECT{ cl, y, cr, y + itemH }, HitListItem + i);
        }
        RestoreDC(dc, saved);
        if (maxScroll_ > 0) {
            int sx = R - S(10), sw = S(4);
            fillRound(dc, sx, listViewport_.top + S(4), sx + sw, listViewport_.bottom - S(4), sw / 2, RGB(27, 40, 52), CLR_INVALID);
            int thumbH = std::max(S(34), (int)((double)vh * vh / total));
            int avail = vh - S(8) - thumbH;
            int thumbY = listViewport_.top + S(4) + (maxScroll_ > 0 ? (int)((double)avail * scrollOffset_ / maxScroll_) : 0);
            fillRound(dc, sx, thumbY, sx + sw, thumbY + thumbH, sw / 2, RGB(75, 105, 122), CLR_INVALID);
        }
    }

    RECT removeRc{ L + S(20), B - S(54), R - S(20), B - S(18) };
    drawButton(dc, removeRc, HitRemove, L"Убрать из списка", 0, state_.selected >= 0);
}

void App::drawPreview(HDC dc, const RECT& area, const WallpaperItem& item, const Thumbnail& thumb) {
    if (!thumb.valid()) {
        drawLabel(dc, fontHeading_, kRed, L"Файл недоступен", area, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    int aw = area.right - area.left, ah = area.bottom - area.top;
    int gh = std::max(S(4), S(clampGlyphSize(item.glyphSize)));
    int gw = std::max(1, (int)std::lround(gh * 0.6));
    int baseCols = std::max(1, (int)std::ceil((double)aw / gw));
    int baseRows = std::max(1, (int)std::ceil((double)ah / gh));
    int density = effectiveDensity(item);
    int cols = std::max(1, (int)std::lround(baseCols * density / 100.0));
    int rows = std::max(1, (int)std::lround(baseRows * density / 100.0));
    double cw = (double)aw / cols, ch = (double)ah / rows;
    double glyphFit = std::min({ 1.0, cw / gw, ch / gh });
    int drawGh = std::max(3, (int)std::lround(gh * glyphFit));
    int drawGw = std::max(2, (int)std::lround(gw * glyphFit));
    if (previewFontSize_ != drawGh || !fontPreview_) {
        if (fontPreview_) DeleteObject(fontPreview_);
        fontPreview_ = makeUiFont(drawGh, FW_NORMAL, L"Consolas");
        previewFontSize_ = drawGh;
    }
    HGDIOBJ oldFont = SelectObject(dc, fontPreview_);
    SetBkMode(dc, TRANSPARENT);
    static const wchar_t* ramp = L"  .,:;-~=+*!?xoahk#%@";
    const int levels = 20;
    int screenW = std::max(1, GetSystemMetrics(SM_CXSCREEN));
    int screenH = std::max(1, GetSystemMetrics(SM_CYSCREEN));
    double screenAspect = (double)screenW / screenH;
    double mediaAspect = item.width > 0 && item.height > 0 ? (double)item.width / item.height : (double)thumb.width / thumb.height;
    double rectW = 1.0, rectH = 1.0;
    switch (std::clamp(item.fit, 0, 3)) {
    case 1:
        if (mediaAspect > screenAspect) rectH = screenAspect / mediaAspect;
        else rectW = mediaAspect / screenAspect;
        break;
    case 2:
        rectW = rectH = 1.0;
        break;
    case 3:
        if (item.width > 0 && item.height > 0) { rectW = (double)item.width / screenW; rectH = (double)item.height / screenH; }
        break;
    default:
        if (mediaAspect > screenAspect) rectW = mediaAspect / screenAspect;
        else rectH = screenAspect / mediaAspect;
        break;
    }
    double rectX = (1.0 - rectW) * 0.5, rectY = (1.0 - rectH) * 0.5;
    // The cached cover is letterboxed inside the thumbnail; address only the real picture.
    double sourceW = thumb.width, sourceH = thumb.height, sourceX = 0.0, sourceY = 0.0;
    if (item.width > 0 && item.height > 0) {
        double fit = std::min((double)thumb.width / item.width, (double)thumb.height / item.height);
        sourceW = item.width * fit; sourceH = item.height * fit;
        sourceX = (thumb.width - sourceW) * 0.5; sourceY = (thumb.height - sourceH) * 0.5;
    }
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            double su = (c + 0.5) / cols, sv = (r + 0.5) / rows;
            double u = (su - rectX) / rectW, v = (sv - rectY) / rectH;
            if (u < 0.0 || u > 1.0 || v < 0.0 || v > 1.0) continue;
            int sx = std::clamp((int)(sourceX + u * sourceW), 0, thumb.width - 1);
            int sy = std::clamp((int)(sourceY + v * sourceH), 0, thumb.height - 1);
            const uint8_t* px = thumb.bgra.data() + ((size_t)sy * thumb.width + sx) * 4;
            double b = px[0] / 255.0, g = px[1] / 255.0, rr = px[2] / 255.0;
            double lum = 0.2126 * rr + 0.7152 * g + 0.0722 * b;
            double mapped = std::pow(std::clamp(lum * 1.32, 0.0, 1.0), 0.72);
            int gi = std::clamp((int)std::lround(mapped * (levels - 1)), 0, levels - 1);
            if (gi == 0) continue;
            int ir, ig, ib;
            if (item.mono) { ir = 140; ig = 237; ib = 171; }
            else {
                auto lift = [](double x) { return std::clamp(std::pow(std::clamp(x, 0.0, 1.0), 0.82) * 1.16 * 1.14, 0.0, 1.0); };
                ir = (int)(lift(rr) * 255.0 + 0.5); ig = (int)(lift(g) * 255.0 + 0.5); ib = (int)(lift(b) * 255.0 + 0.5);
            }
            SetTextColor(dc, RGB(ir, ig, ib));
            int x = area.left + (int)std::lround(c * cw + (cw - drawGw) * 0.5);
            int y = area.top + (int)std::lround(r * ch + (ch - drawGh) * 0.5);
            wchar_t chw = ramp[gi];
            TextOutW(dc, x, y, &chw, 1);
        }
    }
    SelectObject(dc, oldFont);
}

void App::drawSlider(HDC dc, int id, const RECT& row, const wchar_t* label, const std::wstring& value, double t, bool enabled, const std::vector<std::wstring>*) {
    int cx = row.left + S(136);
    int x0 = cx, x1 = cx + S(360);
    int cy = (row.top + row.bottom) / 2;
    RECT lr{ row.left, row.top, cx - S(8), row.bottom };
    drawLabel(dc, fontBody_, enabled ? kSub : kMuted, label, lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    t = std::clamp(t, 0.0, 1.0);
    int thx = x0 + (int)std::lround((x1 - x0) * t);
    fillRound(dc, x0, cy - S(3), x1, cy + S(3), S(3), enabled ? kTrack : RGB(26, 36, 47), CLR_INVALID);
    if (thx > x0) fillRound(dc, x0, cy - S(3), std::max(x0 + S(6), thx), cy + S(3), S(3), enabled ? kAccent : RGB(65, 84, 99), CLR_INVALID);
    bool active = enabled && (hoverId_ == id || dragId_ == id);
    int radius = S(active ? 9 : 8);
    if (active) fillCircle(dc, thx, cy, radius + S(4), RGB(24, 48, 39));
    fillCircle(dc, thx, cy, radius, enabled ? RGB(215, 250, 228) : RGB(92, 111, 126));
    fillCircle(dc, thx, cy, std::max(2, radius - S(4)), enabled ? kAccent : RGB(72, 91, 106));
    RECT vr{ x1 + S(20), row.top, row.right, row.bottom };
    drawLabel(dc, fontButton_, enabled ? kAccent : kMuted, value, vr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    RECT track{ x0 - S(10), row.top, x1 + S(10), row.bottom };
    if (id == HitGlyph) glyphTrack_ = track;
    else if (id == HitDensity) densityTrack_ = track;
    else if (id == HitFps) fpsTrack_ = track;
    else if (id == HitSpeed) speedTrack_ = track;
    if (enabled) addHit(track, id);
}

void App::drawDetails(HDC dc, const RECT& panel) {
    int L = panel.left, T = panel.top, R = panel.right, B = panel.bottom;
    if (state_.selected < 0 || state_.selected >= (int)state_.items.size()) {
        int cx = (L + R) / 2;
        RECT art{ cx - S(150), T + S(170), cx + S(150), T + S(255) };
        drawLabel(dc, fontLogo_, RGB(59, 92, 81), L">_", art, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        RECT h1{ L + S(40), T + S(270), R - S(40), T + S(304) };
        drawLabel(dc, fontHeading_, kText, L"Добавьте первое видео или фото", h1, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        RECT h2{ L + S(80), T + S(312), R - S(80), T + S(358) };
        drawLabel(dc, fontSmall_, kSub, L"Перетащите файлы в окно или выберите их на диске.\nВидео оживёт цветными символами, фото станет статичной ASCII-картиной.", h2, DT_CENTER | DT_TOP | DT_WORDBREAK);
        RECT btn{ cx - S(112), T + S(380), cx + S(112), T + S(424) };
        drawButton(dc, btn, HitAdd, L"Добавить файлы", 1, true);
        return;
    }
    int idx = state_.selected;
    const auto& it = state_.items[idx];
    const auto& th = thumbs_[idx];

    int pw = S(448), ph = S(252);
    int px = L + (R - L - pw) / 2;
    int py = T + S(20);
    RECT prev{ px, py, px + pw, py + ph };
    fillRound(dc, prev.left, prev.top, prev.right, prev.bottom, S(12), RGB(6, 10, 15), RGB(36, 53, 66), S(1));
    int saved = SaveDC(dc);
    IntersectClipRect(dc, prev.left + S(1), prev.top + S(1), prev.right - S(1), prev.bottom - S(1));
    drawPreview(dc, prev, it, th);
    RestoreDC(dc, saved);
    // re-stroke the frame above the preview
    fillRound(dc, prev.left, prev.top, prev.right, prev.bottom, S(12), CLR_INVALID, RGB(37, 54, 68), S(1));

    std::wstring caption = it.isImage ? L"ASCII-предпросмотр · фото" : L"ASCII-предпросмотр · обложка ролика";
    SIZE cs = measureLabel(dc, fontTiny_, caption);
    int pillW = (int)cs.cx + S(20), pillH = S(24);
    fillRound(dc, prev.left + S(12), prev.top + S(12), prev.left + S(12) + pillW, prev.top + S(12) + pillH, S(8), RGB(12, 19, 27), RGB(34, 50, 63), S(1));
    RECT capRc{ prev.left + S(22), prev.top + S(12), prev.left + S(12) + pillW, prev.top + S(12) + pillH };
    drawLabel(dc, fontTiny_, kSub, caption, capRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    RECT nameRc{ L + S(24), T + S(282), R - S(24), T + S(312) };
    drawLabel(dc, fontHeading_, kText, it.title, nameRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    std::wstring meta = metaLine(it);
    if (missing_[idx]) meta += L"  ·  файл не найден";
    RECT metaRc{ L + S(25), T + S(313), R - S(24), T + S(334) };
    drawLabel(dc, fontSmall_, missing_[idx] ? kRed : kSub, meta, metaRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    // colour mode
    int rowY = T + S(340);
    RECT colorLabel{ L + S(24), rowY, L + S(158), rowY + S(32) };
    drawLabel(dc, fontBody_, kSub, L"Цвет", colorLabel, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    int cx = L + S(160);
    RECT colorRc{ cx, rowY, cx + S(154), rowY + S(32) };
    RECT monoRc{ cx + S(164), rowY, cx + S(318), rowY + S(32) };
    drawButton(dc, colorRc, HitColor, L"Цветной", it.mono ? 0 : 3, true);
    drawButton(dc, monoRc, HitMono, L"Монохром", it.mono ? 3 : 0, true);

    // scaling mode
    int fitY = T + S(376);
    RECT fitLabel{ L + S(24), fitY, L + S(158), fitY + S(32) };
    drawLabel(dc, fontBody_, kSub, L"Масштаб", fitLabel, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    struct FitButton { const wchar_t* label; int id; int mode; };
    FitButton fitButtons[] = {
        { L"Заполнить", HitFitFill, 0 }, { L"Вписать", HitFitContain, 1 },
        { L"Растянуть", HitFitStretch, 2 }, { L"По центру", HitFitCenter, 3 }
    };
    for (int i = 0; i < 4; ++i) {
        int bx = cx + S(148) * i;
        RECT br{ bx, fitY, bx + S(140), fitY + S(32) };
        drawButton(dc, br, fitButtons[i].id, fitButtons[i].label, std::clamp(it.fit, 0, 3) == fitButtons[i].mode ? 3 : 0, true);
    }

    int glyphIndex = 0;
    for (int i = 0; i < kGlyphSizeCount; ++i) if (kGlyphSizes[i] == clampGlyphSize(it.glyphSize)) glyphIndex = i;
    int densityIndex = 0;
    for (int i = 0; i < kDensityCount; ++i) if (kDensityValues[i] == normalizeDensity(it.density)) densityIndex = i;
    int speedIndex = std::clamp((int)std::lround((clampSpeed(it.speed) - 0.25) / 0.05), 0, 15);

    static const int fpsValues[] = { 15, 24, 30, 60, 0 };
    int fpsIndex = 0;
    for (int i = 0; i < 5; ++i) if (fpsValues[i] == normalizeFpsLimit(it.fpsLimit)) fpsIndex = i;

    RECT glyphRow{ L + S(24), T + S(412), R - S(24), T + S(444) };
    drawSlider(dc, HitGlyph, glyphRow, L"Размер символа", format(L"%d px", kGlyphSizes[glyphIndex]), glyphIndex / (double)(kGlyphSizeCount - 1), true);

    RECT densityRow{ L + S(24), T + S(448), R - S(24), T + S(480) };
    int dens = kDensityValues[densityIndex];
    std::wstring densVal = dens == 0 ? L"Авто (100%)" : format(L"%d%%", dens);
    drawSlider(dc, HitDensity, densityRow, L"Плотность", densVal, densityIndex / (double)(kDensityCount - 1), true);

    RECT fpsRow{ L + S(24), T + S(484), R - S(24), T + S(516) };
    int fpsLimit = fpsValues[fpsIndex];
    std::wstring fpsVal = it.isImage ? L"Только для видео" : (fpsLimit == 0 ? format(L"Экран (%d)", displayHz_) : format(L"%d fps", fpsLimit));
    drawSlider(dc, HitFps, fpsRow, L"Частота кадров", fpsVal, fpsIndex / 4.0, !it.isImage);

    RECT speedRow{ L + S(24), T + S(520), R - S(24), T + S(552) };
    std::wstring speedVal = it.isImage ? L"Только для видео" : format(L"%.2fx", 0.25 + speedIndex * 0.05);
    drawSlider(dc, HitSpeed, speedRow, L"Скорость", speedVal, speedIndex / 15.0, !it.isImage);

    // notice or live metrics
    RECT infoRc{ L + S(24), T + S(558), R - S(24), T + S(580) };
    double now = nowSeconds();
    bool noticeActive = !notice_.empty() && (noticeUntil_ <= 0.0 || now < noticeUntil_);
    if (noticeActive) {
        drawLabel(dc, fontSmall_, noticeIsError_ ? kRed : kAccent, notice_, infoRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    } else if (state_.applied && state_.active == idx && player_ && player_->isActive()) {
        std::wstring info;
        COLORREF col = kSub;
        if (it.isImage) {
            info = format(L"Фото статично · ОЗУ: %.0f МБ · ЦП: %.1f%%", workingSetMb_, cpuPercent_);
        } else if (player_->state() == PlayerState::Playing && pauseReasons_ == 0) {
            info = format(L"Обновления: %.0f fps  ·  ОЗУ: %.0f МБ  ·  ЦП: %.1f%%", measuredUpdates_, workingSetMb_, cpuPercent_);
        } else {
            info = format(L"Отрисовка остановлена · ОЗУ: %.0f МБ", workingSetMb_);
        }
        drawLabel(dc, fontSmall_, col, info, infoRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    } else {
        drawLabel(dc, fontSmall_, kMuted, L"Настройте вид и нажмите «Применить обои».", infoRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    // bottom actions
    int by = B - S(60), bh = S(40);
    RECT applyRc{ L + S(24), by, L + S(24) + S(230), by + bh };
    bool already = state_.applied && state_.active == idx;
    std::wstring applyLabel = missing_[idx] ? L"Найти файл заново" : (already ? L"Перезапустить обои" : L"Применить обои");
    drawButton(dc, applyRc, HitApply, applyLabel, already ? 0 : 1, true);
    RECT pauseRc{ applyRc.right + S(10), by, applyRc.right + S(10) + S(150), by + bh };
    bool manual = (pauseReasons_ & ManualPause) != 0;
    bool pauseEnabled = already && !it.isImage && player_ && player_->isActive();
    drawButton(dc, pauseRc, HitPause, manual ? L"Продолжить" : L"Пауза", 0, pauseEnabled);
    RECT detachRc{ pauseRc.right + S(10), by, pauseRc.right + S(10) + S(154), by + bh };
    drawButton(dc, detachRc, HitDetach, L"Снять обои", 2, state_.applied);
}

void App::onMouseDown(int x, int y) {
    int id = hitTest(x, y);
    if (id == HitGlyph || id == HitDensity || id == HitFps || id == HitSpeed) {
        dragId_ = id;
        SetCapture(hwnd_);
        updateSliderFromX(id, x);
        return;
    }
    if (id != HitNone) {
        pressedId_ = id;
        hoverId_ = id;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void App::onMouseMove(int x, int y) {
    if (!trackingMouse_) {
        TRACKMOUSEEVENT tme{}; tme.cbSize = sizeof(tme); tme.dwFlags = TME_LEAVE; tme.hwndTrack = hwnd_;
        if (TrackMouseEvent(&tme)) trackingMouse_ = true;
    }
    if (dragId_ != HitNone) { updateSliderFromX(dragId_, x); return; }
    int id = hitTest(x, y);
    if (id != hoverId_) {
        hoverId_ = id;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void App::onMouseUp(int x, int y) {
    if (dragId_ != HitNone) {
        dragId_ = HitNone;
        ReleaseCapture();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    int id = pressedId_;
    pressedId_ = HitNone;
    if (id != HitNone && hitTest(x, y) == id) {
        InvalidateRect(hwnd_, nullptr, FALSE);
        activateHit(id);
    } else {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void App::onMouseLeave() {
    trackingMouse_ = false;
    if (dragId_ == HitNone && hoverId_ != HitNone) {
        hoverId_ = HitNone;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void App::onMouseWheel(int delta) {
    if (maxScroll_ <= 0) return;
    scrollOffset_ -= (delta / WHEEL_DELTA) * S(144);
    scrollOffset_ = std::clamp(scrollOffset_, 0, maxScroll_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::updateSliderFromX(int id, int x) {
    if (state_.selected < 0 || state_.selected >= (int)state_.items.size()) return;
    auto& it = state_.items[state_.selected];
    auto fraction = [&](const RECT& track) -> double {
        double w = std::max(1, (int)(track.right - track.left));
        return std::clamp((x - track.left) / w, 0.0, 1.0);
    };
    if (id == HitGlyph) {
        int k = std::clamp((int)std::lround(fraction(glyphTrack_) * (kGlyphSizeCount - 1)), 0, kGlyphSizeCount - 1);
        if (it.glyphSize != kGlyphSizes[k]) { it.glyphSize = kGlyphSizes[k]; onAppearanceChanged(); }
    } else if (id == HitDensity) {
        int k = std::clamp((int)std::lround(fraction(densityTrack_) * (kDensityCount - 1)), 0, kDensityCount - 1);
        if (it.density != kDensityValues[k]) { it.density = kDensityValues[k]; onAppearanceChanged(); }
    } else if (id == HitFps) {
        if (it.isImage) return;
        static const int vals[] = { 15, 24, 30, 60, 0 };
        int k = std::clamp((int)std::lround(fraction(fpsTrack_) * 4.0), 0, 4);
        if (normalizeFpsLimit(it.fpsLimit) != vals[k]) onFpsChanged(vals[k]);
    } else if (id == HitSpeed) {
        if (it.isImage) return;
        int k = std::clamp((int)std::lround(fraction(speedTrack_) * 15.0), 0, 15);
        double v = clampSpeed(0.25 + 0.05 * k);
        if (std::abs(it.speed - v) > 0.001) onSpeedChanged(v);
    }
}

void App::activateHit(int id) {
    if (id >= HitListItem && id < HitListItem + (int)state_.items.size()) {
        setSelected(id - HitListItem);
        return;
    }
    switch (id) {
    case HitAdd:
        addFiles(pickMediaFiles(hwnd_, false));
        break;
    case HitRemove:
        removeSelected();
        break;
    case HitApply:
        applySelected();
        break;
    case HitPause:
        toggleManualPause();
        break;
    case HitDetach:
        if (state_.applied) removeWallpaper(true);
        break;
    case HitAutostart:
        toggleAutostart();
        break;
    case HitColor:
        if (state_.selected >= 0 && state_.items[state_.selected].mono) {
            state_.items[state_.selected].mono = false;
            onAppearanceChanged();
        }
        break;
    case HitMono:
        if (state_.selected >= 0 && !state_.items[state_.selected].mono) {
            state_.items[state_.selected].mono = true;
            onAppearanceChanged();
        }
        break;
    case HitFitFill:
    case HitFitContain:
    case HitFitStretch:
    case HitFitCenter:
        if (state_.selected >= 0 && state_.selected < (int)state_.items.size()) {
            int mode = id - HitFitFill;
            if (state_.items[state_.selected].fit != mode) {
                state_.items[state_.selected].fit = mode;
                onAppearanceChanged();
            }
        }
        break;
    default: break;
    }
}
