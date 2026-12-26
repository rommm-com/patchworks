// Patchworks for Windows: a thin Win32 window (Unicode, per-monitor DPI) around the patcher core.
//
// Start options for checks: --shot <out.bmp> [--dark|--light] [--rom <file>] [--patch <file>] [--language xx] [--apply <target>]
//                           [--list <folder|address>] [--pick <number>] [--no-picture]
// The texts on the picture go into <out.bmp>.txt.

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <wincodec.h>
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include "../../i18n/I18n.h"
#include "../PatchFiles.h"
#include "../Palette.h"
#include "../cli/CommandLine.h"
#include "AddressDialog.h"
#include "ListServer.h"
#include "WinKit.h"

using namespace smas;
using i18n::tr;
using patcher::narrow;
using patcher::wide;

namespace {

// Sizes in device independent pixels (1/96 inch).
constexpr int kMargin = 20;
constexpr int kJobWidth = 480;
constexpr int kListWidth = 320;
constexpr int kListHead = 40;               // from the heading of the list to its first card
constexpr int kSymbolSide = 28;
constexpr int kRowCard = 76;
constexpr int kRowGap = 8;
constexpr int kThumbWidth = 80;
constexpr int kThumbHeight = 60;
constexpr int kThumbRadius = 6;
constexpr int kThumbIconPx = 28;
constexpr int kThumbPixels = 3 * kThumbWidth;       // kept with every patch, enough for a display at 300 percent
constexpr int kHighestItem = 255;           // pixels, the system allows no more for an item of a list box
constexpr int kRowsInView = 5;              // the window grows to show this many without scrolling
constexpr int kLeastListedHeight = 400;
constexpr int kNameLines = 2;
constexpr int kGap = 12;
constexpr int kPad = 14;
constexpr int kCardRadius = 12;
constexpr int kTitlePx = 15;
constexpr int kTextPx = 13;
constexpr int kMarkWidth = 22;
constexpr int kPreviewWidth = 240;
constexpr int kPreviewHeight = 240;
constexpr int kButtonHeight = 38;
constexpr int kSwitchHeight = 28;
constexpr int kSwitchBox = 18;
constexpr int kHeadBytes = 16;
constexpr int kDefaultDpi = 96;
constexpr UINT kButtonId = 100;
constexpr UINT kListId = 101;
constexpr UINT kReloadId = 102;
constexpr UINT kAddressId = 103;
constexpr UINT kPictureId = 104;
constexpr UINT kAddressCommand = 0x0010;    // in the window menu, where the last four bits belong to the system
constexpr UINT kReloadCommand = 0x0020;
constexpr UINT kListBegins = WM_APP + 1;
constexpr UINT kListGoesOn = WM_APP + 2;
constexpr UINT kListEnds = WM_APP + 3;
// What the tab key goes through, in this order.
enum Focus { kFocusReload, kFocusAddress, kFocusList, kFocusPatch, kFocusRom, kFocusPicture, kFocusApply, kFocusCount };
constexpr wchar_t kClassName[] = L"PatchwerkWindow";
constexpr wchar_t kSymbolFont[] = L"Segoe UI Symbol";
constexpr wchar_t kTextFont[] = L"Segoe UI";
constexpr wchar_t kMarkGood[] = L"\x2714";
constexpr wchar_t kMarkWarning[] = L"\x26A0";
constexpr wchar_t kMarkBad[] = L"\x2716";
constexpr wchar_t kIconFont[] = L"Segoe MDL2 Assets";
constexpr wchar_t kReloadIcon[] = L"\xE72C";
constexpr wchar_t kLinkIcon[] = L"\xE71B";
constexpr wchar_t kPuzzleIcon[] = L"\xEA86";
constexpr wchar_t kTickIcon[] = L"\xE73E";
constexpr wchar_t kSettings[] = L"Software\\Patchwerk";
constexpr wchar_t kAddressSetting[] = L"ListAddress";
constexpr wchar_t kPictureSetting[] = L"WithPicture";       // on until the person switches it off

std::string fileName(const std::string& path) {
    const size_t cut = path.find_last_of("/\\");
    return cut == std::string::npos ? path : path.substr(cut + 1);
}

std::string folderOf(const std::string& path) {
    const size_t cut = path.find_last_of("/\\");
    return cut == std::string::npos ? std::string() : path.substr(0, cut);
}

COLORREF colour(uint32_t rgb) {
    return RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
}

struct Rect {
    int left = 0, top = 0, right = 0, bottom = 0;
    RECT win() const { return RECT{left, top, right, bottom}; }
    bool has(int x, int y) const { return x >= left && x < right && y >= top && y < bottom; }
};

// A picture as the system draws it.
struct Picture {
    HBITMAP bitmap = nullptr;
    int width = 0, height = 0;
    Picture() = default;
    Picture(HBITMAP from, int w, int h) : bitmap(from), width(w), height(h) {}
    Picture(Picture&& other) noexcept : bitmap(std::exchange(other.bitmap, nullptr)), width(other.width), height(other.height) {}
    Picture& operator=(Picture&& other) noexcept {
        std::swap(bitmap, other.bitmap);
        width = other.width;
        height = other.height;
        return *this;
    }
    ~Picture() {
        if (bitmap != nullptr) DeleteObject(bitmap);
    }
};

struct Row {
    patcher::ListedPatch patch;
    Picture thumb;
    bool open() const { return patch.mark != patcher::Mark::Bad; }
    bool is(const patcher::ListEntry& chosen) const { return open() && patch.entry == chosen; }
};

// What the loading thread sends to the window. Of two loads only the later one counts.
struct ListBegin {
    int turn;
    std::string problem;
};
struct ListPatch {
    int turn;
    patcher::ListedPatch patch;
};

struct App {
    HWND window = nullptr;
    HWND button = nullptr;
    HWND list = nullptr, reload = nullptr, address = nullptr, picture = nullptr, tips = nullptr;
    WNDPROC plainSwitch = nullptr;      // what a check box of the system does
    int dpi = kDefaultDpi;
    bool dark = false;
    HFONT title = nullptr, text = nullptr, symbols = nullptr, bold = nullptr, icons = nullptr, bigIcons = nullptr;
    int focus = kFocusPatch;

    std::string patchPath, romPath, romProblem;
    patcher::PatchFile patch;
    std::vector<uint8_t> rom;
    patcher::PatchInfo patchInfo;
    patcher::RomInfo romInfo;
    bool havePatch = false, haveRom = false;
    bool withPicture = true;            // whether the picture of a patch goes beside the new game
    bool hasPicture() const { return havePatch && !patch.picture.empty(); }
    std::wstring message;
    patcher::Mark messageMark = patcher::Mark::Good;

    Picture preview;

    std::vector<Row> rows;
    bool listed = false;                // whether the window shows the list at all
    bool loading = false;
    std::string listFolder;             // of the patches shown; empty when they come from an address
    patcher::ListEntry chosen;          // the patch taken from the list
    std::wstring listMessage;
    bool listMessageBad = false;
    std::atomic<int> listTurn{0};

    Rect listHead, listMessageRect, listRect;
    Rect patchCard, romCard, previewRect, previewTextRect, messageRect, switchRect, buttonRect;
    int clientWidth = 0, clientHeight = 0;

    std::string shotPath, applyTarget, startRom, startPatch, startList;
    size_t startPick = 0;
    std::vector<std::string>* words = nullptr;      // collects the texts that are drawn
};

App app;

int px(int dip) { return MulDiv(dip, app.dpi, kDefaultDpi); }
const patcher::Scheme& scheme() { return app.dark ? patcher::kDark : patcher::kLight; }

HFONT makeFont(int pixels, int weight, const wchar_t* face) {
    return CreateFontW(-px(pixels), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
}

void makeFonts() {
    for (HFONT* font : {&app.title, &app.text, &app.symbols, &app.bold, &app.icons, &app.bigIcons}) {
        if (*font != nullptr) DeleteObject(*font);
    }
    app.title = makeFont(kTitlePx, FW_SEMIBOLD, kTextFont);
    app.text = makeFont(kTextPx, FW_NORMAL, kTextFont);
    app.bold = makeFont(kTextPx, FW_SEMIBOLD, kTextFont);
    app.symbols = makeFont(kTextPx + 3, FW_NORMAL, kSymbolFont);
    app.icons = makeFont(kTextPx + 3, FW_NORMAL, kIconFont);
    app.bigIcons = makeFont(kThumbIconPx, FW_NORMAL, kIconFont);
}

bool systemUsesDark() {
    DWORD value = 1;
    DWORD size = sizeof(value);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size);
    return value == 0;
}

void applyTitleBarLook() {
    // Attribute 20 asks for a dark title bar (19 on older builds of Windows 10); the call is looked up so that older systems still start.
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (dwm == nullptr) return;
    using SetAttribute = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    const auto set = reinterpret_cast<SetAttribute>(reinterpret_cast<void*>(GetProcAddress(dwm, "DwmSetWindowAttribute")));
    const BOOL on = app.dark ? TRUE : FALSE;
    if (set != nullptr && FAILED(set(app.window, 20, &on, sizeof(on)))) set(app.window, 19, &on, sizeof(on));
    FreeLibrary(dwm);
    // The scroll bar of the list follows a theme of its own.
    HMODULE themes = LoadLibraryW(L"uxtheme.dll");
    if (themes == nullptr) return;
    using SetTheme = HRESULT(WINAPI*)(HWND, LPCWSTR, LPCWSTR);
    const auto theme = reinterpret_cast<SetTheme>(reinterpret_cast<void*>(GetProcAddress(themes, "SetWindowTheme")));
    if (theme != nullptr && app.list != nullptr) theme(app.list, app.dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    FreeLibrary(themes);
}

int windowDpi(HWND window) {
    using GetDpi = UINT(WINAPI*)(HWND);
    const auto get = reinterpret_cast<GetDpi>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow")));
    return get != nullptr && window != nullptr ? static_cast<int>(get(window)) : kDefaultDpi;
}

// --- pictures, decoded by the system ---

struct Releaser {
    void operator()(IUnknown* object) const { object->Release(); }
};
template <typename T> using Held = std::unique_ptr<T, Releaser>;

// With `cover` the picture is made no larger than it takes to fill a box of that many pixels in the shape of a thumbnail.
Picture decode(const std::vector<uint8_t>& png, int cover = 0) {
    if (png.empty()) return {};
    IWICImagingFactory* made = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, reinterpret_cast<void**>(&made)))) return {};
    const Held<IWICImagingFactory> factory(made);
    IWICStream* stream = nullptr;
    if (FAILED(factory->CreateStream(&stream))) return {};
    const Held<IWICStream> source(stream);
    if (FAILED(source->InitializeFromMemory(const_cast<BYTE*>(png.data()), static_cast<DWORD>(png.size())))) return {};
    IWICBitmapDecoder* reader = nullptr;
    if (FAILED(factory->CreateDecoderFromStream(source.get(), nullptr, WICDecodeMetadataCacheOnDemand, &reader))) return {};
    const Held<IWICBitmapDecoder> decoder(reader);
    IWICBitmapFrameDecode* first = nullptr;
    if (FAILED(decoder->GetFrame(0, &first))) return {};
    const Held<IWICBitmapFrameDecode> frame(first);
    IWICFormatConverter* changer = nullptr;
    if (FAILED(factory->CreateFormatConverter(&changer))) return {};
    const Held<IWICFormatConverter> converter(changer);
    if (FAILED(converter->Initialize(frame.get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) return {};
    UINT width = 0, height = 0;
    converter->GetSize(&width, &height);
    if (width == 0 || height == 0) return {};
    IWICBitmapSource* pixels = converter.get();
    Held<IWICBitmapScaler> scaler;
    const double scale = std::max(static_cast<double>(cover) / width, static_cast<double>(cover) * kThumbHeight / kThumbWidth / height);
    if (cover > 0 && scale < 1.0) {
        IWICBitmapScaler* shrinker = nullptr;
        if (FAILED(factory->CreateBitmapScaler(&shrinker))) return {};
        scaler.reset(shrinker);
        width = std::max(1u, static_cast<UINT>(width * scale));
        height = std::max(1u, static_cast<UINT>(height * scale));
        if (FAILED(scaler->Initialize(converter.get(), width, height, WICBitmapInterpolationModeFant))) return {};
        pixels = scaler.get();
    }
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = static_cast<LONG>(width);
    info.bmiHeader.biHeight = -static_cast<LONG>(height);
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    Picture picture(CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0), static_cast<int>(width), static_cast<int>(height));
    if (picture.bitmap == nullptr || FAILED(pixels->CopyPixels(nullptr, width * 4, width * height * 4, static_cast<BYTE*>(bits)))) return {};
    return picture;
}

// --- text measuring and layout ---

int textHeight(HDC dc, HFONT font, const std::wstring& text, int width) {
    if (text.empty()) return 0;
    HGDIOBJ old = SelectObject(dc, font);
    RECT r = {0, 0, width, 0};
    DrawTextW(dc, text.c_str(), -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, old);
    return r.bottom - r.top;
}

int lineHeight(HDC dc, HFONT font) {
    TEXTMETRICW metric;
    HGDIOBJ old = SelectObject(dc, font);
    GetTextMetricsW(dc, &metric);
    SelectObject(dc, old);
    return metric.tmHeight;
}

std::wstring cardDetail(bool have, const std::string& path) {
    return have || !path.empty() ? wide(fileName(path)) : wide(patcher::label(patcher::Label::Drop));
}

int cardHeight(HDC dc, int width, const std::string& path, const std::string& advice) {
    const int inner = width - 2 * px(kPad);
    int height = 2 * px(kPad) + lineHeight(dc, app.title) + px(2) + lineHeight(dc, app.text);
    if (!advice.empty()) height += px(2) + textHeight(dc, app.text, wide(advice), inner);
    (void)path;
    return height;
}

int rowHeight() { return std::min(px(kRowCard + kRowGap), kHighestItem); }
int rowCard() { return rowHeight() - px(kRowGap); }

void layoutList(HDC dc) {
    const int margin = px(kMargin);
    app.listHead = {margin, margin, margin + px(kListWidth), margin + px(kSymbolSide)};
    int top = margin + px(kListHead);
    app.listMessageRect = {margin, top, margin + px(kListWidth), top};
    if (!app.listMessage.empty()) {
        app.listMessageRect.bottom += textHeight(dc, app.bold, app.listMessage, px(kListWidth));
        top = app.listMessageRect.bottom + px(kGap);
    }
    app.listRect = {margin, top, margin + px(kListWidth), top + std::min(static_cast<int>(app.rows.size()), kRowsInView) * rowHeight()};
}

void layout() {
    HDC dc = GetDC(app.window);
    const int margin = px(kMargin);
    const int cardWidth = px(kJobWidth);
    const int left = margin + (app.listed ? px(kListWidth) + margin : 0);
    const int right = left + cardWidth;
    app.clientWidth = right + margin;
    if (app.listed) layoutList(dc);
    int y = margin + (app.listed ? px(kListHead) : 0);
    const std::string patchAdvice = app.havePatch ? app.patchInfo.advice : std::string();
    app.patchCard = {left, y, right, y + cardHeight(dc, cardWidth, app.patchPath, patchAdvice)};
    y = app.patchCard.bottom + px(kGap);
    app.romCard = {left, y, right, y + cardHeight(dc, cardWidth, app.romPath, app.romPath.empty() ? std::string() : app.romInfo.advice)};
    y = app.romCard.bottom + px(kGap);
    const patcher::PatchPackage& package = app.patchInfo.package;
    const bool showPackage = app.havePatch && !package.empty();
    app.previewRect = app.previewTextRect = {left, y, left, y};
    if (showPackage) {
        const Picture& preview = app.preview;
        const double scale = preview.bitmap != nullptr ? std::min({static_cast<double>(kPreviewWidth) / preview.width, static_cast<double>(kPreviewHeight) / preview.height, 1.0}) : 0.0;
        const int imageW = static_cast<int>(px(preview.width) * scale), imageH = static_cast<int>(px(preview.height) * scale);
        app.previewRect = {left, y, left + imageW, y + imageH};
        const int textLeft = app.previewRect.right + (imageW > 0 ? px(kGap) : 0);
        const int textWidth = right - textLeft;
        std::string meta = package.author;
        if (!package.version.empty()) meta += (meta.empty() ? "" : " \xC2\xB7 ") + package.version;
        int textH = 0;
        if (!package.name.empty()) textH += textHeight(dc, app.title, wide(package.name), textWidth) + px(2);
        if (!meta.empty()) textH += textHeight(dc, app.text, wide(meta), textWidth) + px(2);
        if (!package.description.empty()) textH += textHeight(dc, app.text, wide(package.description), textWidth);
        app.previewTextRect = {textLeft, y, right, y + textH};
        y += std::max(imageH, textH) + px(kGap);
    }
    if (!app.message.empty()) {
        const int h = textHeight(dc, app.bold, app.message, cardWidth);
        app.messageRect = {left, y, right, y + h};
        y += h + px(kGap);
    } else {
        app.messageRect = {left, y, left, y};
    }
    app.switchRect = {left, y, left, y};
    if (app.hasPicture()) {
        const int side = px(kSwitchBox);
        RECT words = {0, 0, 0, 0};
        HGDIOBJ old = SelectObject(dc, app.text);
        DrawTextW(dc, wide(patcher::label(patcher::Label::WithPicture)).c_str(), -1, &words, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, old);
        app.switchRect = {left, y, std::min(right, left + side + px(kRowGap) + static_cast<int>(words.right) + px(4)), y + px(kSwitchHeight)};
        y = app.switchRect.bottom;
    }
    y += px(kGap) / 2;
    app.buttonRect = {left, y, right, y + px(kButtonHeight)};
    app.clientHeight = app.buttonRect.bottom + margin;
    if (app.listed) app.clientHeight = std::max({app.clientHeight, app.listRect.bottom + margin, px(kLeastListedHeight)});
    ReleaseDC(app.window, dc);
}

DWORD windowStyle() { return WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | (app.listed ? WS_THICKFRAME : 0); }

// The whole window around a client area, measured for the dpi of the window; older systems only know that of the system.
SIZE frameAround(int width, int height) {
    RECT frame = {0, 0, width, height};
    using AdjustForDpi = BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
    const auto adjust = reinterpret_cast<AdjustForDpi>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi")));
    if (adjust != nullptr) adjust(&frame, windowStyle(), FALSE, 0, static_cast<UINT>(app.dpi));
    else AdjustWindowRect(&frame, windowStyle(), FALSE);
    return {frame.right - frame.left, frame.bottom - frame.top};
}

void placeControls() {
    RECT client = {};
    GetClientRect(app.window, &client);
    const auto place = [](HWND control, const Rect& at) { SetWindowPos(control, nullptr, at.left, at.top, at.right - at.left, at.bottom - at.top, SWP_NOZORDER | SWP_NOACTIVATE); };
    place(app.button, app.buttonRect);
    place(app.picture, app.switchRect);
    ShowWindow(app.picture, app.hasPicture() ? SW_SHOWNA : SW_HIDE);
    for (HWND control : {app.list, app.reload, app.address}) ShowWindow(control, app.listed && (control != app.list || !app.rows.empty()) ? SW_SHOWNA : SW_HIDE);
    if (!app.listed) return;
    const int side = px(kSymbolSide), right = app.listHead.right;
    place(app.address, {right - side, app.listHead.top, right, app.listHead.bottom});
    place(app.reload, {right - 2 * side - px(4), app.listHead.top, right - side - px(4), app.listHead.bottom});
    // The list takes the height the person has given the window.
    place(app.list, {app.listRect.left, app.listRect.top, app.listRect.right, std::max(app.listRect.top, static_cast<int>(client.bottom) - px(kMargin))});
}

// As high as it has to be; with a list the person may make it higher.
void fitWindow() {
    layout();
    RECT client = {};
    GetClientRect(app.window, &client);
    if (GetWindowLongPtrW(app.window, GWL_STYLE) & WS_THICKFRAME) app.clientHeight = std::max(app.clientHeight, static_cast<int>(client.bottom));
    SetWindowLongPtrW(app.window, GWL_STYLE, static_cast<LONG_PTR>(windowStyle() | (IsWindowVisible(app.window) ? WS_VISIBLE : 0)));
    const SIZE size = frameAround(app.clientWidth, app.clientHeight);
    SetWindowPos(app.window, nullptr, 0, 0, size.cx, size.cy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    placeControls();
    InvalidateRect(app.window, nullptr, TRUE);
}

// --- drawing ---

COLORREF markColour(patcher::Mark mark) {
    const patcher::Scheme& s = scheme();
    return colour(mark == patcher::Mark::Good ? s.good : mark == patcher::Mark::Warning ? s.warning : s.bad);
}

const wchar_t* markGlyph(patcher::Mark mark) {
    return mark == patcher::Mark::Good ? kMarkGood : mark == patcher::Mark::Warning ? kMarkWarning : kMarkBad;
}

void drawText(HDC dc, HFONT font, COLORREF color, const std::wstring& text, RECT r, UINT flags) {
    if (app.words != nullptr && font != app.icons && font != app.bigIcons && font != app.symbols && !text.empty()) app.words->push_back(narrow(text));
    HGDIOBJ old = SelectObject(dc, font);
    SetTextColor(dc, color);
    DrawTextW(dc, text.c_str(), -1, &r, flags | DT_NOPREFIX);
    SelectObject(dc, old);
}

void drawSurface(HDC dc, const Rect& at, uint32_t fill, uint32_t border) {
    HPEN pen = CreatePen(PS_SOLID, std::max(1, px(1)), colour(border));
    HBRUSH brush = CreateSolidBrush(colour(fill));
    HGDIOBJ oldPen = SelectObject(dc, pen);
    HGDIOBJ oldBrush = SelectObject(dc, brush);
    RoundRect(dc, at.left, at.top, at.right, at.bottom, px(kCardRadius) * 2, px(kCardRadius) * 2);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(pen);
    DeleteObject(brush);
}

void drawPicture(HDC dc, const Picture& picture, const Rect& from, const Rect& to) {
    HDC source = CreateCompatibleDC(dc);
    HGDIOBJ old = SelectObject(source, picture.bitmap);
    SetStretchBltMode(dc, HALFTONE);
    SetBrushOrgEx(dc, 0, 0, nullptr);
    StretchBlt(dc, to.left, to.top, to.right - to.left, to.bottom - to.top, source, from.left, from.top, from.right - from.left, from.bottom - from.top, SRCCOPY);
    SelectObject(source, old);
    DeleteDC(source);
}

void drawThumb(HDC dc, const Row& row, const Rect& box) {
    const patcher::Scheme& s = scheme();
    const int saved = SaveDC(dc);
    HRGN round = CreateRoundRectRgn(box.left, box.top, box.right + 1, box.bottom + 1, 2 * px(kThumbRadius), 2 * px(kThumbRadius));
    SelectClipRgn(dc, round);
    DeleteObject(round);
    HBRUSH behind = CreateSolidBrush(colour(s.background));
    const RECT whole = box.win();
    FillRect(dc, &whole, behind);
    DeleteObject(behind);
    if (row.thumb.bitmap != nullptr) {
        // As much of the picture as has the shape of the box, out of its middle.
        const int width = std::min(row.thumb.width, row.thumb.height * kThumbWidth / kThumbHeight), height = std::min(row.thumb.height, row.thumb.width * kThumbHeight / kThumbWidth);
        const int left = (row.thumb.width - width) / 2, top = (row.thumb.height - height) / 2;
        drawPicture(dc, row.thumb, {left, top, left + width, top + height}, box);
    } else {
        SetBkMode(dc, TRANSPARENT);
        drawText(dc, app.bigIcons, colour(s.textQuiet), kPuzzleIcon, whole, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    RestoreDC(dc, saved);
}

// One patch of the list: picture, name, version and original.
void drawRow(HDC dc, const Row& row, const Rect& card, bool chosen, bool focused) {
    const patcher::Scheme& s = scheme();
    const bool open = row.open();
    drawSurface(dc, card, chosen ? s.accent : open ? s.surface : s.background, chosen ? s.accent : s.border);
    const int inset = (rowCard() - px(kThumbHeight)) / 2;
    const Rect thumb = {card.left + inset, card.top + inset, card.left + inset + px(kThumbWidth), card.top + inset + px(kThumbHeight)};
    drawThumb(dc, row, thumb);
    const std::wstring name = wide(row.patch.title());
    const int left = thumb.right + px(kGap), right = card.right - inset;
    const int nameHeight = std::min(textHeight(dc, app.title, name, right - left), kNameLines * lineHeight(dc, app.title)), line = lineHeight(dc, app.text);
    int y = card.top + (card.bottom - card.top - nameHeight - px(2) - line) / 2;
    drawText(dc, app.title, colour(chosen ? s.accentText : open ? s.text : s.textQuiet), name, RECT{left, y, right, y + nameHeight}, DT_LEFT | DT_WORDBREAK | DT_EDITCONTROL | DT_END_ELLIPSIS);
    y += nameHeight + px(2);
    drawText(dc, app.text, colour(chosen ? s.accentText : open ? s.textQuiet : s.bad), wide(row.patch.line()), RECT{left, y, right, y + line}, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    // The accent of the chosen patch shows the place of the keys by itself.
    if (focused && !chosen) {
        RECT ring = {card.left + px(3), card.top + px(3), card.right - px(3), card.bottom - px(3)};
        SetTextColor(dc, colour(s.text));
        DrawFocusRect(dc, &ring);
    }
}

void drawSymbol(HDC dc, const Rect& at, const wchar_t* icon, bool focused) {
    drawText(dc, app.icons, colour(scheme().textQuiet), icon, at.win(), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (!focused) return;
    const RECT ring = at.win();
    SetTextColor(dc, colour(scheme().text));
    DrawFocusRect(dc, &ring);
}

void drawCard(HDC dc, const Rect& card, const std::wstring& title, const std::wstring& detail, bool have, patcher::Mark mark, const std::wstring& status, const std::string& advice, bool focused) {
    const patcher::Scheme& s = scheme();
    drawSurface(dc, card, s.surface, s.border);
    const int pad = px(kPad);
    int y = card.top + pad;
    const int markLeft = card.right - pad - px(kMarkWidth);
    int statusRight = card.right - pad;
    if (have) {
        drawText(dc, app.symbols, markColour(mark), markGlyph(mark), RECT{markLeft, y, card.right - pad, y + lineHeight(dc, app.title)}, DT_RIGHT | DT_SINGLELINE);
        statusRight = markLeft - px(4);
        drawText(dc, app.bold, markColour(mark), status, RECT{card.left + pad, y, statusRight, y + lineHeight(dc, app.title)}, DT_RIGHT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    }
    drawText(dc, app.title, colour(s.text), title, RECT{card.left + pad, y, statusRight, y + lineHeight(dc, app.title)}, DT_LEFT | DT_SINGLELINE);
    y += lineHeight(dc, app.title) + px(2);
    drawText(dc, app.text, colour(s.textQuiet), detail, RECT{card.left + pad, y, card.right - pad, y + lineHeight(dc, app.text)}, DT_LEFT | DT_SINGLELINE | DT_PATH_ELLIPSIS);
    y += lineHeight(dc, app.text) + px(2);
    if (!advice.empty()) drawText(dc, app.text, colour(s.text), wide(advice), RECT{card.left + pad, y, card.right - pad, card.bottom - pad}, DT_LEFT | DT_WORDBREAK);
    if (focused) {
        RECT ring = RECT{card.left + px(3), card.top + px(3), card.right - px(3), card.bottom - px(3)};
        SetTextColor(dc, colour(s.text));
        DrawFocusRect(dc, &ring);
    }
}

void drawButton(HDC dc, const Rect& rect, bool enabled, bool focused) {
    const patcher::Scheme& s = scheme();
    drawSurface(dc, rect, enabled ? s.accent : s.surface, enabled ? s.accent : s.border);
    drawText(dc, app.title, colour(enabled ? s.accentText : s.textQuiet), wide(patcher::label(patcher::Label::Apply)), rect.win(), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (focused) {
        RECT ring = RECT{rect.left + px(4), rect.top + px(4), rect.right - px(4), rect.bottom - px(4)};
        SetTextColor(dc, colour(enabled ? s.accentText : s.text));
        DrawFocusRect(dc, &ring);
    }
}

void drawSwitch(HDC dc, const Rect& at, bool on, bool focused) {
    const patcher::Scheme& s = scheme();
    const int side = px(kSwitchBox), top = at.top + (at.bottom - at.top - side) / 2;
    const Rect box = {at.left, top, at.left + side, top + side};
    HPEN pen = CreatePen(PS_SOLID, std::max(1, px(1)), colour(on ? s.accent : s.border));
    HBRUSH brush = CreateSolidBrush(colour(on ? s.accent : s.surface));
    HGDIOBJ oldPen = SelectObject(dc, pen), oldBrush = SelectObject(dc, brush);
    RoundRect(dc, box.left, box.top, box.right, box.bottom, px(6), px(6));
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(pen);
    DeleteObject(brush);
    if (on) drawText(dc, app.icons, colour(s.accentText), kTickIcon, box.win(), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    const RECT words = {box.right + px(kRowGap), at.top, at.right, at.bottom};
    drawText(dc, app.text, colour(s.text), wide(patcher::label(patcher::Label::WithPicture)), words, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    if (!focused) return;
    const RECT ring = {words.left - px(2), at.top + px(3), at.right, at.bottom - px(3)};
    SetTextColor(dc, colour(s.text));
    DrawFocusRect(dc, &ring);
}

// A check box of the system, so that readers of the screen know it as one, but in the colours of the window.
LRESULT CALLBACK switchProc(HWND control, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_PAINT) {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(control, &paint);
        RECT all;
        GetClientRect(control, &all);
        HBRUSH background = CreateSolidBrush(colour(scheme().background));
        FillRect(dc, &all, background);
        DeleteObject(background);
        SetBkMode(dc, TRANSPARENT);
        drawSwitch(dc, {0, 0, static_cast<int>(all.right), static_cast<int>(all.bottom)}, SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED, GetFocus() == control);
        EndPaint(control, &paint);
        return 0;
    }
    const LRESULT result = CallWindowProcW(app.plainSwitch, control, message, wParam, lParam);
    // The system draws these changes at once and by itself.
    if (message == BM_SETCHECK || message == BM_SETSTATE || message == WM_SETFOCUS || message == WM_KILLFOCUS) RedrawWindow(control, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
    return result;
}

bool canApply() {
    return app.havePatch && app.haveRom && app.patchInfo.mark != patcher::Mark::Bad && app.romInfo.mark != patcher::Mark::Bad;
}

// Everything but the controls, which have windows of their own; `withControls` draws those too.
void paintAll(HDC dc, int width, int height, bool withControls) {
    const patcher::Scheme& s = scheme();
    HBRUSH background = CreateSolidBrush(colour(s.background));
    RECT all = {0, 0, width, height};
    FillRect(dc, &all, background);
    DeleteObject(background);
    SetBkMode(dc, TRANSPARENT);
    const bool hasFocus = GetFocus() == app.window;
    if (app.listed) {
        drawText(dc, app.title, colour(s.text), wide(patcher::label(patcher::Label::Patches)), app.listHead.win(), DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        drawText(dc, app.bold, colour(app.listMessageBad ? s.bad : s.textQuiet), app.listMessage, app.listMessageRect.win(), DT_LEFT | DT_WORDBREAK);
    }
    if (app.listed && withControls) {
        const int side = px(kSymbolSide), right = app.listHead.right;
        drawSymbol(dc, {right - side, app.listHead.top, right, app.listHead.bottom}, kLinkIcon, false);
        drawSymbol(dc, {right - 2 * side - px(4), app.listHead.top, right - side - px(4), app.listHead.bottom}, kReloadIcon, false);
        for (size_t k = 0; k < app.rows.size(); ++k) {
            const int top = app.listRect.top + static_cast<int>(k) * rowHeight();
            if (top + rowCard() > height) break;
            drawRow(dc, app.rows[k], {app.listRect.left, top, app.listRect.right, top + rowCard()}, app.rows[k].is(app.chosen), false);
        }
    }
    drawCard(dc, app.patchCard, wide(patcher::label(patcher::Label::Patch)), cardDetail(app.havePatch || !app.patchPath.empty(), app.patchPath), !app.patchPath.empty(),
             app.patchInfo.mark, wide(app.patchInfo.text), app.havePatch ? app.patchInfo.advice : std::string(), hasFocus && app.focus == kFocusPatch);
    drawCard(dc, app.romCard, wide(patcher::label(patcher::Label::Rom)), cardDetail(app.haveRom || !app.romPath.empty(), app.romPath), !app.romPath.empty(),
             app.romInfo.mark, wide(app.romInfo.text), app.romPath.empty() ? std::string() : app.romInfo.advice, hasFocus && app.focus == kFocusRom);
    const patcher::PatchPackage& package = app.patchInfo.package;
    if (app.havePatch && !package.empty()) {
        if (app.preview.bitmap != nullptr) drawPicture(dc, app.preview, {0, 0, app.preview.width, app.preview.height}, app.previewRect);
        RECT r = app.previewTextRect.win();
        if (!package.name.empty()) {
            drawText(dc, app.title, colour(s.text), wide(package.name), r, DT_LEFT | DT_WORDBREAK);
            r.top += textHeight(dc, app.title, wide(package.name), r.right - r.left) + px(2);
        }
        std::string meta = package.author;
        if (!package.version.empty()) meta += (meta.empty() ? "" : " \xC2\xB7 ") + package.version;
        if (!meta.empty()) {
            drawText(dc, app.text, colour(s.textQuiet), wide(meta), r, DT_LEFT | DT_WORDBREAK);
            r.top += textHeight(dc, app.text, wide(meta), r.right - r.left) + px(2);
        }
        if (!package.description.empty()) drawText(dc, app.text, colour(s.textQuiet), wide(package.description), r, DT_LEFT | DT_WORDBREAK);
    }
    if (!app.message.empty()) drawText(dc, app.bold, markColour(app.messageMark), app.message, app.messageRect.win(), DT_LEFT | DT_WORDBREAK);
    if (withControls && app.hasPicture()) drawSwitch(dc, app.switchRect, app.withPicture, false);
    if (withControls) drawButton(dc, app.buttonRect, canApply(), false);
}

bool saveShot(const std::string& path) {
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    const int width = app.clientWidth;
    const int height = app.clientHeight;
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 24;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(dc, bitmap);
    std::vector<std::string> words;
    app.words = &words;
    paintAll(dc, width, height, true);
    app.words = nullptr;
    GdiFlush();
    std::ofstream texts(std::filesystem::path(wide(path) + L".txt"), std::ios::binary);
    for (const std::string& word : words) texts << word << '\n';
    const int stride = (width * 3 + 3) & ~3;
    BITMAPFILEHEADER header = {};
    header.bfType = 0x4D42;
    header.bfOffBits = sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER);
    header.bfSize = header.bfOffBits + static_cast<DWORD>(stride * height);
    std::ofstream out(std::filesystem::path(wide(path)), std::ios::binary);
    out.write(reinterpret_cast<const char*>(&header), sizeof(header));
    out.write(reinterpret_cast<const char*>(&info.bmiHeader), sizeof(info.bmiHeader));
    out.write(static_cast<const char*>(bits), static_cast<std::streamsize>(stride) * height);
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    return static_cast<bool>(out);
}

// --- choosing files ---

void refresh() {
    if (!app.patchPath.empty() && app.havePatch) app.patchInfo = patcher::inspectPatch(app.patch.bytes, app.patch.sidecar);
    if (!app.romPath.empty()) {
        if (app.haveRom) {
            app.romInfo = patcher::inspectRom(app.rom, app.havePatch ? app.patch.bytes : std::vector<uint8_t>(), app.patchInfo);
        } else {
            app.romInfo = patcher::RomInfo();
            app.romInfo.text = app.romProblem;
        }
    }
    app.preview = decode(app.havePatch ? app.patchInfo.package.preview : std::vector<uint8_t>());
    EnableWindow(app.button, canApply() ? TRUE : FALSE);
    fitWindow();
}

void choosePatch(const std::string& path) {
    if (path.empty()) return;
    SendMessageW(app.list, LB_SETCURSEL, static_cast<WPARAM>(-1), 0);
    app.chosen = patcher::ListEntry();
    app.patchPath = path;
    std::string problem;
    app.havePatch = patcher::readPatchFile(path, app.patch, problem);
    app.patchInfo = patcher::PatchInfo();
    if (!app.havePatch) app.patchInfo.text = problem;
    app.message.clear();
}

void chooseRom(const std::string& path) {
    if (path.empty()) return;
    app.romPath = path;
    app.haveRom = patcher::readWhole(path, patcher::kLargestRomFile, app.rom, app.romProblem);
    if (!app.haveRom) app.rom.clear();
    app.message.clear();
}

void takeFile(const std::string& path) {
    std::vector<uint8_t> head(kHeadBytes, 0);
    std::ifstream in(std::filesystem::path(wide(path)), std::ios::binary);
    in.read(reinterpret_cast<char*>(head.data()), kHeadBytes);
    head.resize(static_cast<size_t>(in.gcount()));
    if (patcher::looksLikePatch(head)) choosePatch(path);
    else chooseRom(path);
}

std::string openDialog(bool forPatch) {
    wchar_t file[MAX_PATH * 4] = {};
    OPENFILENAMEW open = {};
    open.lStructSize = sizeof(open);
    open.hwndOwner = app.window;
    open.lpstrFile = file;
    open.nMaxFile = static_cast<DWORD>(sizeof(file) / sizeof(file[0]));
    open.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_HIDEREADONLY;
    static const wchar_t kPatchFilter[] = L"IPS, BPS\0*.ips;*.bps\0\0";
    if (forPatch) open.lpstrFilter = kPatchFilter;
    return GetOpenFileNameW(&open) ? narrow(file) : std::string();
}

void runWithTarget(const std::string& target) {
    patcher::Outcome outcome;
    // The save dialog has asked about replacing; the core still never writes over the files it read.
    const bool done = patcher::patchWith(app.patch, app.romPath, target, true, {app.patchPath}, app.withPicture, outcome);
    app.messageMark = done ? patcher::Mark::Good : patcher::Mark::Bad;
    app.message = wide(patcher::resultText(outcome, target));
    fitWindow();
    if (done && app.shotPath.empty()) {
        const std::wstring argument = L"/select,\"" + wide(target) + L"\"";
        ShellExecuteW(nullptr, L"open", L"explorer.exe", argument.c_str(), nullptr, SW_SHOWNORMAL);
    }
}

void apply() {
    if (!canApply()) return;
    wchar_t file[MAX_PATH * 4] = {};
    const std::wstring suggestion = wide(patcher::outputFileName(app.patchPath, app.romPath));
    const std::wstring extension = wide(patcher::outputExtension(app.romPath));
    std::wstring filter = extension;
    filter.push_back(L'\0');
    filter += L"*." + extension;
    filter.push_back(L'\0');
    wcsncpy(file, suggestion.c_str(), sizeof(file) / sizeof(file[0]) - 1);
    const std::wstring folder = wide(folderOf(app.romPath));
    const std::wstring title = wide(patcher::label(patcher::Label::Save));
    OPENFILENAMEW save = {};
    save.lStructSize = sizeof(save);
    save.hwndOwner = app.window;
    save.lpstrFile = file;
    save.nMaxFile = static_cast<DWORD>(sizeof(file) / sizeof(file[0]));
    save.lpstrFilter = filter.c_str();
    save.lpstrDefExt = extension.c_str();
    save.lpstrInitialDir = folder.empty() ? nullptr : folder.c_str();
    save.lpstrTitle = title.c_str();
    save.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_HIDEREADONLY;
    if (GetSaveFileNameW(&save)) runWithTarget(narrow(file));
}

void activate(int which) {
    if (which == kFocusPatch) {
        const std::string path = openDialog(true);
        if (!path.empty()) choosePatch(path);
    } else if (which == kFocusRom) {
        const std::string path = openDialog(false);
        if (!path.empty()) chooseRom(path);
    } else {
        apply();
        return;
    }
    refresh();
}

// The window that takes the keys at a stop of the tab key; the two cards belong to the main window.
HWND windowAt(int stop) {
    switch (stop) {
        case kFocusReload: return app.reload;
        case kFocusAddress: return app.address;
        case kFocusList: return app.list;
        case kFocusPicture: return app.picture;
        case kFocusApply: return app.button;
        default: return app.window;
    }
}

void moveFocus(bool backwards) {
    int now = app.focus;
    for (int stop = 0; stop < kFocusCount; ++stop) {
        if (windowAt(stop) != app.window && windowAt(stop) == GetFocus()) now = stop;
    }
    do now = (now + (backwards ? kFocusCount - 1 : 1)) % kFocusCount;
    while (windowAt(now) != app.window && (!IsWindowEnabled(windowAt(now)) || (GetWindowLongPtrW(windowAt(now), GWL_STYLE) & WS_VISIBLE) == 0));
    app.focus = now;
    SetFocus(windowAt(now));
    InvalidateRect(app.window, nullptr, FALSE);
}

// --- the list of patches ---

std::string exeFolder() {
    wchar_t path[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, path, static_cast<DWORD>(sizeof(path) / sizeof(path[0])));
    return folderOf(narrow(path));
}

std::string storedAddress() {
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kSettings, kAddressSetting, RRF_RT_REG_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS || size < sizeof(wchar_t)) return {};
    std::wstring value(size / sizeof(wchar_t), L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, kSettings, kAddressSetting, RRF_RT_REG_SZ, nullptr, &value[0], &size) != ERROR_SUCCESS) return {};
    return patcher::listAddress(narrow(value.c_str()));
}

void storeAddress(const std::string& address) {
    const std::wstring value = wide(address);
    if (address.empty()) RegDeleteKeyValueW(HKEY_CURRENT_USER, kSettings, kAddressSetting);
    else RegSetKeyValueW(HKEY_CURRENT_USER, kSettings, kAddressSetting, REG_SZ, value.c_str(), static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
}

bool storedPicture() {
    DWORD value = 1, size = sizeof(value);
    RegGetValueW(HKEY_CURRENT_USER, kSettings, kPictureSetting, RRF_RT_REG_DWORD, nullptr, &value, &size);
    return value != 0;
}

void switchPicture() {
    app.withPicture = SendMessageW(app.picture, BM_GETCHECK, 0, 0) == BST_CHECKED;
    const DWORD value = app.withPicture ? 1 : 0;
    RegSetKeyValueW(HKEY_CURRENT_USER, kSettings, kPictureSetting, REG_DWORD, &value, sizeof(value));
}

void sayInList(const std::string& message, bool bad) {
    app.listMessage = wide(message);
    app.listMessageBad = bad;
}

void clearRows() {
    app.rows.clear();
    SendMessageW(app.list, LB_RESETCONTENT, 0, 0);
}

void chooseListed(size_t index) {
    if (index >= app.rows.size() || !app.rows[index].open()) return;
    const patcher::ListedPatch& patch = app.rows[index].patch;
    app.patchPath = app.listFolder.empty() ? patch.entry.file : app.listFolder + "\\" + patch.entry.file;
    app.patch = {patch.bytes, std::string(), patch.picture};
    app.havePatch = true;
    app.chosen = patch.entry;
    app.message.clear();
    SendMessageW(app.list, LB_SETCURSEL, index, 0);
    refresh();
}

void addRow(const patcher::ListedPatch& patch) {
    app.rows.push_back({patch, decode(patch.info.package.preview, kThumbPixels)});
    // Its text is what a screen reader says.
    SendMessageW(app.list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wide(patch.title() + ", " + patch.line()).c_str()));
    if (patch.entry == app.chosen) chooseListed(app.rows.size() - 1);
}

void listReady() {
    app.loading = false;
    if (app.rows.size() == 1 && app.patchPath.empty()) chooseListed(0);
    fitWindow();
}

// Runs on a thread of its own and tells the window what comes in.
void loadFrom(const std::string& address, int turn) {
    patcher::ListServer server;
    const patcher::Fetch fetch = [&server](const std::string& file, uint64_t most, std::vector<uint8_t>& bytes) { return server.get(file, most, bytes); };
    const auto send = [](UINT message, auto* content) {
        if (!PostMessageW(app.window, message, 0, reinterpret_cast<LPARAM>(content))) delete content;
    };
    std::vector<patcher::ListEntry> entries;
    const std::string problem = patcher::fetchList(address, fetch, entries);
    send(kListBegins, new ListBegin{turn, problem});
    for (const patcher::ListEntry& entry : entries) {
        if (turn != app.listTurn) return;
        send(kListGoesOn, new ListPatch{turn, patcher::fetchListed(address, entry, fetch)});
    }
    send(kListEnds, new ListBegin{turn, problem});
}

// The patches that came with the program, or those of the address the person or the list itself gives.
void loadList() {
    const int turn = ++app.listTurn;
    const bool startsWithAddress = app.startList.find("://") != std::string::npos;
    const std::string folder = app.startList.empty() ? exeFolder() + "\\" + patcher::kListFolder : app.startList;
    std::string address = startsWithAddress ? patcher::listAddress(app.startList) : app.startList.empty() ? storedAddress() : std::string();
    std::vector<patcher::ListedPatch> patches;
    std::string problem;
    const bool there = !startsWithAddress && (patcher::readListFolder(folder, patches, problem) || !problem.empty());
    app.listFolder = there ? folder : std::string();
    if (address.empty() && there) address = patcher::listFolderAddress(folder);
    clearRows();
    app.listed = there || !address.empty();
    sayInList(!problem.empty() || !patches.empty() ? problem : patcher::label(patcher::Label::NoPatches), !problem.empty());
    for (const patcher::ListedPatch& patch : patches) addRow(patch);
    if (address.empty()) {
        listReady();
        return;
    }
    app.loading = true;
    sayInList(tr("Lädt …"), false);
    fitWindow();
    std::thread(loadFrom, address, turn).detach();
}

// Without an answer the patches that came with the program stay.
void beginList(const ListBegin& begin) {
    if (begin.turn != app.listTurn || !begin.problem.empty()) return;
    app.listFolder.clear();
    clearRows();
    fitWindow();
}

void goOnWithList(const ListPatch& next) {
    if (next.turn != app.listTurn) return;
    addRow(next.patch);
    fitWindow();
}

void endList(const ListBegin& end) {
    if (end.turn != app.listTurn) return;
    sayInList(!end.problem.empty() || !app.rows.empty() ? end.problem : patcher::label(patcher::Label::NoPatches), !end.problem.empty());
    listReady();
}

void changeAddress() {
    std::string address = storedAddress();
    if (!patcher::askAddress(app.window, address)) return;
    storeAddress(address);
    loadList();
}

// A patch that cannot be chosen gives the mark back to the one that was.
void listSelectionChanged() {
    const LRESULT index = SendMessageW(app.list, LB_GETCURSEL, 0, 0);
    if (index != LB_ERR && app.rows[static_cast<size_t>(index)].open()) {
        chooseListed(static_cast<size_t>(index));
        return;
    }
    const auto before = std::find_if(app.rows.begin(), app.rows.end(), [](const Row& row) { return row.is(app.chosen); });
    SendMessageW(app.list, LB_SETCURSEL, before == app.rows.end() ? static_cast<WPARAM>(-1) : static_cast<WPARAM>(before - app.rows.begin()), 0);
}

// --- controls that draw themselves ---

void drawItem(const DRAWITEMSTRUCT& item) {
    const bool focused = (item.itemState & ODS_FOCUS) != 0;
    const Rect box = {static_cast<int>(item.rcItem.left), static_cast<int>(item.rcItem.top), static_cast<int>(item.rcItem.right), static_cast<int>(item.rcItem.bottom)};
    HBRUSH background = CreateSolidBrush(colour(scheme().background));
    FillRect(item.hDC, &item.rcItem, background);
    DeleteObject(background);
    SetBkMode(item.hDC, TRANSPARENT);
    if (item.CtlID == kButtonId) drawButton(item.hDC, box, (item.itemState & ODS_DISABLED) == 0, focused);
    else if (item.CtlID == kReloadId || item.CtlID == kAddressId) drawSymbol(item.hDC, box, item.CtlID == kReloadId ? kReloadIcon : kLinkIcon, focused);
    else if (item.itemID < app.rows.size()) drawRow(item.hDC, app.rows[item.itemID], {box.left, box.top, box.right, box.top + rowCard()}, (item.itemState & ODS_SELECTED) != 0, focused);
}

HWND makeControl(const wchar_t* kind, const std::string& name, DWORD style, UINT id) {
    return CreateWindowExW(0, kind, wide(name).c_str(), WS_CHILD | WS_TABSTOP | style, 0, 0, 10, 10, app.window, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
}

void addTip(HWND control, const char* tip) {
    std::wstring text = wide(tip);
    TOOLINFOW tool = {};
    tool.cbSize = sizeof(tool);
    tool.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    tool.hwnd = app.window;
    tool.uId = reinterpret_cast<UINT_PTR>(control);
    tool.lpszText = &text[0];
    SendMessageW(app.tips, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
}

void makeControls() {
    app.button = makeControl(L"BUTTON", patcher::label(patcher::Label::Apply), WS_VISIBLE | BS_OWNERDRAW, kButtonId);
    app.picture = makeControl(L"BUTTON", patcher::label(patcher::Label::WithPicture), BS_AUTOCHECKBOX, kPictureId);
    app.plainSwitch = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(app.picture, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(switchProc)));
    SendMessageW(app.picture, BM_SETCHECK, app.withPicture ? BST_CHECKED : BST_UNCHECKED, 0);
    app.list = makeControl(L"LISTBOX", patcher::label(patcher::Label::Patches), WS_VSCROLL | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, kListId);
    app.reload = makeControl(L"BUTTON", tr("Neu laden"), BS_OWNERDRAW, kReloadId);
    app.address = makeControl(L"BUTTON", tr("Adresse"), BS_OWNERDRAW, kAddressId);
    app.tips = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, app.window, nullptr, GetModuleHandleW(nullptr), nullptr);
    addTip(app.reload, tr("Neu laden"));
    addTip(app.address, tr("Adresse"));
    // Without a list the window menu is the way to one.
    HMENU menu = GetSystemMenu(app.window, FALSE);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kAddressCommand, (wide(tr("Adresse…")) + L"\tCtrl+L").c_str());
    AppendMenuW(menu, MF_STRING, kReloadCommand, (wide(tr("Neu laden")) + L"\tF5").c_str());
}

// --- the window ---

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_CREATE:
            app.window = window;
            DragAcceptFiles(window, TRUE);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint;
            HDC dc = BeginPaint(window, &paint);
            RECT client;
            GetClientRect(window, &client);
            HDC memory = CreateCompatibleDC(dc);
            HBITMAP bitmap = CreateCompatibleBitmap(dc, client.right, client.bottom);
            HGDIOBJ old = SelectObject(memory, bitmap);
            paintAll(memory, client.right, client.bottom, false);
            BitBlt(dc, 0, 0, client.right, client.bottom, memory, 0, 0, SRCCOPY);
            SelectObject(memory, old);
            DeleteObject(bitmap);
            DeleteDC(memory);
            EndPaint(window, &paint);
            return 0;
        }
        case WM_DRAWITEM:
            drawItem(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
            return TRUE;
        case WM_CTLCOLORLISTBOX: {
            static HBRUSH behind = nullptr;
            if (behind != nullptr) DeleteObject(behind);
            behind = CreateSolidBrush(colour(scheme().background));
            return reinterpret_cast<LRESULT>(behind);
        }
        case WM_COMMAND:
            if (LOWORD(wParam) == kButtonId) apply();
            else if (LOWORD(wParam) == kPictureId) switchPicture();
            else if (LOWORD(wParam) == kReloadId) loadList();
            else if (LOWORD(wParam) == kAddressId) changeAddress();
            else if (LOWORD(wParam) == kListId && HIWORD(wParam) == LBN_SELCHANGE) listSelectionChanged();
            return 0;
        case WM_SYSCOMMAND:
            if ((wParam & 0xFFF0) == kAddressCommand) changeAddress();
            else if ((wParam & 0xFFF0) == kReloadCommand) loadList();
            else break;
            return 0;
        case kListBegins:
            beginList(*std::unique_ptr<ListBegin>(reinterpret_cast<ListBegin*>(lParam)));
            return 0;
        case kListGoesOn:
            goOnWithList(*std::unique_ptr<ListPatch>(reinterpret_cast<ListPatch*>(lParam)));
            return 0;
        case kListEnds:
            endList(*std::unique_ptr<ListBegin>(reinterpret_cast<ListBegin*>(lParam)));
            return 0;
        case WM_SIZE:
            if (app.button != nullptr) placeControls();
            return 0;
        case WM_GETMINMAXINFO: {
            if (!app.listed || app.clientWidth == 0) break;
            MINMAXINFO* sizes = reinterpret_cast<MINMAXINFO*>(lParam);
            layout();
            const SIZE least = frameAround(app.clientWidth, app.clientHeight);
            sizes->ptMinTrackSize = {least.cx, least.cy};
            sizes->ptMaxTrackSize.x = least.cx;
            return 0;
        }
        case WM_LBUTTONDOWN: {
            const int x = GET_X_LPARAM(lParam), y = GET_Y_LPARAM(lParam);
            SetFocus(window);
            if (app.patchCard.has(x, y)) {
                app.focus = kFocusPatch;
                activate(kFocusPatch);
            } else if (app.romCard.has(x, y)) {
                app.focus = kFocusRom;
                activate(kFocusRom);
            }
            return 0;
        }
        case WM_KEYDOWN:
            if ((wParam == VK_SPACE || wParam == VK_RETURN) && app.focus != kFocusApply) activate(app.focus);
            return 0;
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            InvalidateRect(window, nullptr, FALSE);
            return 0;
        case WM_GETDLGCODE:
            return DLGC_WANTALLKEYS;
        case WM_DROPFILES: {
            HDROP drop = reinterpret_cast<HDROP>(wParam);
            const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
            for (UINT k = 0; k < count; ++k) {
                std::wstring path(DragQueryFileW(drop, k, nullptr, 0) + 1, L'\0');
                DragQueryFileW(drop, k, &path[0], static_cast<UINT>(path.size()));
                path.resize(wcslen(path.c_str()));
                takeFile(narrow(path));
            }
            DragFinish(drop);
            refresh();
            return 0;
        }
        case WM_SETTINGCHANGE:
            if (lParam != 0 && wcscmp(reinterpret_cast<const wchar_t*>(lParam), L"ImmersiveColorSet") == 0 && app.shotPath.empty()) {
                app.dark = systemUsesDark();
                applyTitleBarLook();
                InvalidateRect(window, nullptr, TRUE);
                for (HWND control : {app.button, app.list, app.reload, app.address, app.picture}) InvalidateRect(control, nullptr, TRUE);
            }
            return 0;
        case WM_DPICHANGED: {
            app.dpi = HIWORD(wParam);
            makeFonts();
            SendMessageW(app.list, LB_SETITEMHEIGHT, 0, rowHeight());
            const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(window, nullptr, suggested->left, suggested->top, suggested->right - suggested->left, suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
            fitWindow();
            return 0;
        }
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void readOptions(const std::vector<std::string>& arguments) {
    app.dark = systemUsesDark();
    app.withPicture = storedPicture();
    i18n::setCurrent(i18n::Language::English);     // --language asks for another one
    for (size_t k = 1; k < arguments.size(); ++k) {
        const std::string& name = arguments[k];
        const bool hasValue = k + 1 < arguments.size();
        if (name == "--dark") app.dark = true;
        else if (name == "--light") app.dark = false;
        else if (name == "--no-picture") app.withPicture = false;
        else if (name == "--shot" && hasValue) app.shotPath = arguments[++k];
        else if (name == "--rom" && hasValue) app.startRom = arguments[++k];
        else if (name == "--patch" && hasValue) app.startPatch = arguments[++k];
        else if (name == "--apply" && hasValue) app.applyTarget = arguments[++k];
        else if (name == "--list" && hasValue) app.startList = arguments[++k];
        else if (name == "--pick" && hasValue) app.startPick = static_cast<size_t>(std::max(0, std::atoi(arguments[++k].c_str())));
        else if (name == "--language" && hasValue) i18n::setCurrent(i18n::fromCode(arguments[++k], i18n::Language::English));
        else if (name.rfind("--", 0) != 0) takeFile(name);
    }
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const std::vector<std::string> arguments = patcher::commandLineArguments(0, nullptr);
    readOptions(arguments);

    WNDCLASSEXW windowClass = {};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = windowProc;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = kClassName;
    windowClass.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    windowClass.hIconSm = windowClass.hIcon;
    RegisterClassExW(&windowClass);
    HWND window = CreateWindowExW(WS_EX_ACCEPTFILES, kClassName, L"Patchworks by rommm.com", windowStyle(), CW_USEDEFAULT, CW_USEDEFAULT, 100, 100, nullptr, nullptr, instance, nullptr);
    if (window == nullptr) return 1;
    app.window = window;
    app.dpi = windowDpi(window);
    makeControls();
    makeFonts();
    SendMessageW(app.list, LB_SETITEMHEIGHT, 0, rowHeight());
    applyTitleBarLook();
    if (!app.startPatch.empty()) choosePatch(app.startPatch);
    if (!app.startRom.empty()) chooseRom(app.startRom);
    loadList();
    if (!app.listed && app.patchPath.empty()) choosePatch(patcher::onlyPatchIn(exeFolder()));
    refresh();
    MSG message;
    if (!app.shotPath.empty()) {
        while (app.loading && GetMessageW(&message, nullptr, 0, 0) > 0) DispatchMessageW(&message);
        if (app.startPick > 0) chooseListed(app.startPick - 1);
        if (!app.applyTarget.empty() && canApply()) runWithTarget(app.applyTarget);
        return saveShot(app.shotPath) ? 0 : 1;
    }
    ShowWindow(window, show);
    SetFocus(window);
    UpdateWindow(window);
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (message.message == WM_KEYDOWN && message.wParam == VK_TAB) {
            moveFocus(GetKeyState(VK_SHIFT) < 0);
            continue;
        }
        if (message.message == WM_KEYDOWN && ((message.wParam == 'L' && GetKeyState(VK_CONTROL) < 0) || message.wParam == VK_F5)) {
            PostMessageW(window, WM_SYSCOMMAND, message.wParam == 'L' ? kAddressCommand : kReloadCommand, 0);
            continue;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    app.rows.clear();
    app.preview = Picture();
    CoUninitialize();
    return static_cast<int>(message.wParam);
}
