#include "Replay.h"
#include "UsbScreen.h"
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <iterator>
#include <string>

namespace {
constexpr int timelineMax = 10000;
enum Control {
    OpenLog = 101, OpenTrip, OpenCameras, Demo, Play, Back, Forward, Screenshot,
    Rate, Timeline, Amber, Streets, Cameras, UsbDisplay
};
constexpr double rates[]{0.25, 0.5, 1, 2, 4, 8, 16};
constexpr int firstRow[]{OpenLog, OpenTrip, OpenCameras, Demo, Screenshot, UsbDisplay};
constexpr int secondRow[]{Play, Back, Forward, Rate, Amber, Streets, Cameras};
Replay replay;
UsbScreen usbScreen;
const wchar_t *lastUsbStatus = L"";
HWND mainWindow, statusBar;
bool playing = true, dragging = false;
double fractional = 0;
uint64_t lastTick = 0;

HWND child(int id) { return GetDlgItem(mainWindow, id); }

std::wstring clockText(uint32_t ms) {
    wchar_t display[32]{};
    swprintf(display, std::size(display), L"%02u:%02u.%03u", ms / 60000, ms / 1000 % 60, ms % 1000);
    return display;
}

void refresh(bool slider = true, bool submitFrame = true) {
    if (submitFrame) usbScreen.submit(replay.pixels());
    if (slider) {
        int pos = replay.duration() ? uint64_t(replay.position()) * timelineMax / replay.duration() : 0;
        SendMessageW(child(Timeline), TBM_SETPOS, TRUE, pos);
    }
    const auto &s = replay.state();
    std::wstring text = replay.isDemo() ? L"Деморежим" : replay.file().wstring();
    text += L"  |  " + clockText(replay.position()) + L" / " + clockText(replay.duration());
    text += L"  |  " + (s.speed >= 0 ? std::to_wstring(s.speed) : L"—") + L" км/ч";
    if (s.nav.laneCount) text += L"  |  Полос: " + std::to_wstring(s.nav.laneCount);
    if (s.cameraDistance >= 0) text += L"  |  Камера: " + std::to_wstring(s.cameraDistance) + L" м";
    lastUsbStatus = usbScreen.statusText();
    if (*lastUsbStatus) text += std::wstring(L"  |  ") + lastUsbStatus;
    SetWindowTextW(statusBar, text.c_str());
    RECT bounds{};
    GetClientRect(mainWindow, &bounds);
    bounds.top = 83;
    InvalidateRect(mainWindow, &bounds, FALSE);
}

void play(bool on) {
    playing = on;
    fractional = 0;
    lastTick = GetTickCount64();
    SetWindowTextW(child(Play), on ? L"Пауза" : L"Пуск");
}

void togglePlay() {
    if (!playing && replay.position() >= replay.duration()) replay.seek(0);
    play(!playing);
    refresh();
}

std::filesystem::path fileDialog(bool save, const wchar_t *filter) {
    wchar_t path[4096]{};
    if (save) wcscpy(path, L"hud.bmp");
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = mainWindow;
    dialog.lpstrFile = path;
    dialog.nMaxFile = static_cast<DWORD>(std::size(path));
    dialog.lpstrFilter = filter;
    dialog.lpstrDefExt = save ? L"bmp" : nullptr;
    dialog.Flags = OFN_EXPLORER | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR |
                   (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    if (!(save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog))) return {};
    return path;
}

std::filesystem::path folderDialog() {
    BROWSEINFOW dialog{};
    dialog.hwndOwner = mainWindow;
    dialog.lpszTitle = L"Выберите папку с CAN-логами поездки";
    dialog.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    const auto folder = SHBrowseForFolderW(&dialog);
    if (!folder) return {};
    wchar_t path[MAX_PATH]{};
    const bool result = SHGetPathFromIDListW(folder, path);
    CoTaskMemFree(folder);
    return result ? std::filesystem::path(path) : std::filesystem::path{};
}

void openPath(const std::filesystem::path &path, bool isCamera = false) {
    if (path.empty()) return;
    auto extension = path.extension().wstring();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](wchar_t c) { return static_cast<wchar_t>(towlower(c)); });
    if (isCamera || extension == L".bin") {
        if (!replay.openCameras(path))
            MessageBoxW(mainWindow, L"Не удалось прочитать базу формата CAM1.", L"HUD P4", MB_ICONWARNING);
    } else if (replay.open(path)) play(true);
    else MessageBoxW(mainWindow, L"В файле или папке нет читаемых CAN-кадров.", L"HUD P4", MB_ICONWARNING);
    refresh();
}

void moveBy(int ms) {
    auto position = std::clamp<int64_t>(int64_t(replay.position()) + ms, 0, replay.duration());
    replay.seek(static_cast<uint32_t>(position));
    lastTick = GetTickCount64();
    refresh();
}

void save() {
    const bool resume = playing;
    play(false);
    auto path = fileDialog(true, L"BMP (*.bmp)\0*.bmp\0");
    if (!path.empty() && !replay.saveBmp(path))
        MessageBoxW(mainWindow, L"Не удалось сохранить кадр.", L"HUD P4", MB_ICONWARNING);
    play(resume);
}

HWND control(int id, const wchar_t *type, const wchar_t *label, DWORD style) {
    auto instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(mainWindow, GWLP_HINSTANCE));
    auto button = CreateWindowExW(0, type, label, WS_CHILD | WS_VISIBLE | style,
                                  0, 0, 100, 26, mainWindow,
                                  reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
    SendMessageW(button, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
    return button;
}

void layout(int width, int height) {
    int x = 10;
    for (auto id : firstRow) {
        int w = id == OpenCameras || id == OpenTrip || id == UsbDisplay ? 126 : 102;
        MoveWindow(child(id), x, 8, w, 28, TRUE);
        x += w + 6;
    }
    x = 10;
    for (auto id : secondRow) {
        int w = id == Amber ? 155 : id == Cameras || id == Streets ? 92 : 75;
        MoveWindow(child(id), x, 44, w, id == Rate ? 230 : 28, TRUE);
        x += w + 5;
    }
    MoveWindow(child(Timeline), 10, height - 62, std::max(1, width - 20), 33, TRUE);
    MoveWindow(statusBar, 10, height - 25, std::max(1, width - 20), 24, TRUE);
    InvalidateRect(mainWindow, nullptr, TRUE);
}

void paint(HWND hwnd) {
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(hwnd, &ps);
    RECT client{};
    GetClientRect(hwnd, &client);
    RECT surface{0, 80, client.right, std::max(80L, client.bottom - 66)};
    FillRect(dc, &surface, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
    int w = surface.right, h = surface.bottom - surface.top;
    if (w > 0 && h > 0) {
        if (w * Replay::height > h * Replay::width) w = h * Replay::width / Replay::height;
        else h = w * Replay::height / Replay::width;
        struct {
            BITMAPINFOHEADER header;
            DWORD masks[3];
        } info{};
        info.header.biSize = sizeof(info.header);
        info.header.biWidth = Replay::width;
        info.header.biHeight = -Replay::height;
        info.header.biPlanes = 1;
        info.header.biBitCount = 16;
        info.header.biCompression = BI_BITFIELDS;
        info.masks[0] = 0xf800;
        info.masks[1] = 0x07e0;
        info.masks[2] = 0x001f;
        SetStretchBltMode(dc, HALFTONE);
        SetBrushOrgEx(dc,0,0,nullptr);
        StretchDIBits(dc, (surface.right - w) / 2, surface.top + (surface.bottom - surface.top - h) / 2,
                      w, h, 0, 0, Replay::width, Replay::height, replay.pixels(),
                      reinterpret_cast<const BITMAPINFO *>(&info), DIB_RGB_COLORS, SRCCOPY);
    }
    EndPaint(hwnd, &ps);
}

void timer() {
    const auto tick = GetTickCount64();
    replay.setAnimationTime(uint32_t(tick));
    if (playing && !dragging) {
        int speed = static_cast<int>(SendMessageW(child(Rate), CB_GETCURSEL, 0, 0));
        if (speed < 0 || speed >= static_cast<int>(std::size(rates))) speed = 2;
        fractional += std::min<uint64_t>(tick - lastTick, 250) * rates[speed];
        const auto ms = static_cast<uint32_t>(fractional);
        fractional -= ms;
        replay.advance(ms);
        if (replay.position() >= replay.duration()) {
            if (replay.isDemo()) replay.seek(0);
            else play(false);
        }
        refresh();
    } else if (!dragging) {
        replay.redraw();
        refresh(false,true);
    } else if (lastUsbStatus != usbScreen.statusText()) refresh(false,false);
    lastTick = tick;
}

void scrub(UINT event) {
    const int pos = static_cast<int>(SendMessageW(child(Timeline), TBM_GETPOS, 0, 0));
    auto ms = static_cast<uint32_t>((uint64_t(pos) * replay.duration() + timelineMax / 2) / timelineMax);
    if (event == TB_THUMBTRACK) { dragging = true; return; }
    if (event == TB_THUMBPOSITION) return;
    dragging = false;
    replay.seek(ms);
    lastTick = GetTickCount64();
    refresh();
}

LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
    switch (message) {
        case WM_CREATE: {
            mainWindow = hwnd;
            control(OpenLog, L"BUTTON", L"Открыть лог", BS_PUSHBUTTON | WS_TABSTOP);
            control(OpenTrip, L"BUTTON", L"Папка поездки", BS_PUSHBUTTON | WS_TABSTOP);
            control(OpenCameras, L"BUTTON", L"Загрузить CAM1", BS_PUSHBUTTON | WS_TABSTOP);
            control(Demo, L"BUTTON", L"Демо", BS_PUSHBUTTON | WS_TABSTOP);
            control(Screenshot, L"BUTTON", L"Кадр BMP", BS_PUSHBUTTON | WS_TABSTOP);
            control(UsbDisplay, L"BUTTON", L"USB-экран", BS_AUTOCHECKBOX | WS_TABSTOP);
            control(Play, L"BUTTON", L"Пауза", BS_PUSHBUTTON | WS_TABSTOP);
            control(Back, L"BUTTON", L"−10 с", BS_PUSHBUTTON | WS_TABSTOP);
            control(Forward, L"BUTTON", L"+10 с", BS_PUSHBUTTON | WS_TABSTOP);
            control(Rate, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP);
            for (const auto *label : {L"×0.25", L"×0.5", L"×1", L"×2", L"×4", L"×8", L"×16"})
                SendMessageW(child(Rate), CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
            SendMessageW(child(Rate), CB_SETCURSEL, 2, 0);
            control(Amber, L"BUTTON", L"Янтарные стрелки", BS_AUTOCHECKBOX | WS_TABSTOP);
            control(Streets, L"BUTTON", L"Улицы", BS_AUTOCHECKBOX | WS_TABSTOP);
            control(Cameras, L"BUTTON", L"Камеры", BS_AUTOCHECKBOX | WS_TABSTOP);
            SendMessageW(child(Amber), BM_SETCHECK, replay.preferences.amber ? BST_CHECKED : BST_UNCHECKED, 0);
            SendMessageW(child(Streets), BM_SETCHECK, BST_CHECKED, 0);
            SendMessageW(child(Cameras), BM_SETCHECK, BST_CHECKED, 0);
            control(Timeline, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP);
            SendMessageW(child(Timeline), TBM_SETRANGE, TRUE, MAKELPARAM(0, timelineMax));
            statusBar = control(0, L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS);
            DragAcceptFiles(hwnd, TRUE);
            play(true);
            SetTimer(hwnd, 1, 1000 / replay.preferences.fps, nullptr);
            return 0;
        }
        case WM_SIZE: layout(LOWORD(l), HIWORD(l)); return 0;
        case WM_GETMINMAXINFO: {
            auto *minimum = reinterpret_cast<MINMAXINFO *>(l);
            minimum->ptMinTrackSize = {760, 330};
            return 0;
        }
        case WM_PAINT: paint(hwnd); return 0;
        case WM_TIMER: timer(); return 0;
        case WM_HSCROLL:
            if (reinterpret_cast<HWND>(l) == child(Timeline)) scrub(LOWORD(w));
            return 0;
        case WM_DROPFILES: {
            auto drop = reinterpret_cast<HDROP>(w);
            auto size = DragQueryFileW(drop, 0, nullptr, 0);
            std::wstring path(size + 1, L'\0');
            DragQueryFileW(drop, 0, path.data(), size + 1);
            DragFinish(drop);
            path.resize(size);
            openPath(path);
            return 0;
        }
        case WM_COMMAND:
            switch (LOWORD(w)) {
                case OpenLog: openPath(fileDialog(false, L"CAN-лог (*.txt)\0*.txt\0Все файлы\0*.*\0")); break;
                case OpenTrip: openPath(folderDialog()); break;
                case OpenCameras: openPath(fileDialog(false, L"База CAM1 (*.bin)\0*.bin\0"), true); break;
                case Demo: replay.demo(); play(true); refresh(); break;
                case Play: togglePlay(); break;
                case Back: moveBy(-10000); break;
                case Forward: moveBy(10000); break;
                case Screenshot: save(); break;
                case UsbDisplay:
                    if (SendMessageW(child(UsbDisplay), BM_GETCHECK, 0, 0) == BST_CHECKED) {
                        if (!usbScreen.start(replay.preferences.fps, replay.preferences.quality)) {
                            SendMessageW(child(UsbDisplay), BM_SETCHECK, BST_UNCHECKED, 0);
                            MessageBoxW(mainWindow, L"Не удалось запустить вывод по USB.", L"HUD P4", MB_ICONWARNING);
                        }
                    } else usbScreen.stop();
                    refresh();
                    break;
                case Amber: case Streets: case Cameras: {
                    auto checked = [](int id) { return SendMessageW(child(id), BM_GETCHECK, 0, 0) == BST_CHECKED; };
                    const bool camChanged = checked(Cameras) != replay.preferences.cameras;
                    replay.preferences.amber = checked(Amber);
                    replay.preferences.street = checked(Streets);
                    replay.preferences.cameras = checked(Cameras);
                    if (camChanged) replay.seek(replay.position());
                    else replay.redraw();
                    refresh();
                    break;
                }
            }
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, 1);
            usbScreen.stop();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, message, w, l);
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    SetProcessDPIAware();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_BAR_CLASSES};
    InitCommonControlsEx(&controls);
    if (!replay.begin()) return 1;
    WNDCLASSW cls{};
    cls.lpfnWndProc = windowProc;
    cls.hInstance = instance;
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    cls.lpszClassName = L"HudP4Simulator";
    if (!RegisterClassW(&cls)) return 1;
    HWND window = CreateWindowExW(0, cls.lpszClassName, hudConfig::isMqb ? L"HUD P4 Simulator · MQB" : L"HUD P4 Simulator · MLB Evo",
                                  WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                                  1320, 680, nullptr, nullptr, instance, nullptr);
    if (!window) return 1;
    wchar_t executable[4096]{};
    if (GetModuleFileNameW(nullptr, executable, std::size(executable))) {
        auto cameras = std::filesystem::path(executable).parent_path() / L"cams.bin";
        std::error_code error;
        if (std::filesystem::exists(cameras, error)) replay.openCameras(cameras);
    }
    int count = 0;
    LPWSTR *args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (args) {
        for (int i = 1; i < count; ++i) openPath(args[i]);
        LocalFree(args);
    }
    ACCEL accelerators[]{
        {FVIRTKEY, VK_SPACE, Play}, {FVIRTKEY | FCONTROL, 'O', OpenLog},
        {FVIRTKEY | FCONTROL, 'S', Screenshot},
        {FVIRTKEY | FCONTROL, VK_LEFT, Back}, {FVIRTKEY | FCONTROL, VK_RIGHT, Forward}
    };
    HACCEL keys = CreateAcceleratorTableW(accelerators, std::size(accelerators));
    ShowWindow(window, show);
    refresh();
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (TranslateAcceleratorW(window, keys, &msg)) continue;
        if (IsDialogMessageW(window, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    DestroyAcceleratorTable(keys);
    CoUninitialize();
    return static_cast<int>(msg.wParam);
}
