#include "Replay.h"
#include "UsbScreen.h"
#include "Capture.h"
#include <windows.h>
#include <commctrl.h>
#include <shobjidl.h>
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
    VideoCapture, Rate, Timeline, Amber, Streets, Cameras, UsbDisplay, Language
};
constexpr double rates[]{0.25, 0.5, 1, 2, 4, 8, 16};
constexpr int firstRow[]{OpenLog, OpenTrip, OpenCameras, Demo, Screenshot, VideoCapture, UsbDisplay, Language};
constexpr int secondRow[]{Play, Back, Forward, Rate, Amber, Streets, Cameras};
Replay replay;
capture::Video video;
UsbScreen usbScreen;
const wchar_t *lastUsbStatus = L"";
HWND mainWindow, statusBar;
bool playing = true, dragging = false;
double fractional = 0;
uint64_t lastTick = 0;

HWND child(int id) { return GetDlgItem(mainWindow, id); }

const wchar_t *tr(const wchar_t *ru, const wchar_t *en) {
    return replay.preferences.english ? en : ru;
}

constexpr wchar_t settingsKey[] = L"Software\\HUD P4 Simulator";
void loadLanguage() {
    DWORD value = 0, size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, settingsKey, L"English", RRF_RT_REG_DWORD,
                     nullptr, &value, &size) == ERROR_SUCCESS)
        replay.preferences.english = value == 1;
}

RECT hudSurface(HWND hwnd) {
    RECT bounds{};
    GetClientRect(hwnd, &bounds);
    bounds.top = 80;
    bounds.bottom = std::max(bounds.top, bounds.bottom - 66);
    return bounds;
}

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
    std::wstring text = replay.isDemo() ? tr(L"Деморежим", L"Demo mode") : replay.file().wstring();
    text += L"  |  " + clockText(replay.position()) + L" / " + clockText(replay.duration());
    text += L"  |  " + (s.speed >= 0 ? std::to_wstring(s.speed) : L"—") + tr(L" км/ч", L" km/h");
    if (s.nav.laneCount) text += tr(L"  |  Полос: ", L"  |  Lanes: ") + std::to_wstring(s.nav.laneCount);
    if (s.cameraDistance >= 0) text += tr(L"  |  Камера: ", L"  |  Camera: ") + std::to_wstring(s.cameraDistance) + tr(L" м", L" m");
    lastUsbStatus = usbScreen.statusText(replay.preferences.english);
    if (*lastUsbStatus) text += std::wstring(L"  |  ") + lastUsbStatus;
    static std::wstring previous;
    if (previous != text) { SetWindowTextW(statusBar, text.c_str()); previous = text; }
    RECT bounds = hudSurface(mainWindow);
    InvalidateRect(mainWindow, &bounds, FALSE);
}

void play(bool on) {
    playing = on;
    fractional = 0;
    lastTick = GetTickCount64();
    SetWindowTextW(child(Play), on ? tr(L"Пауза", L"Pause") : tr(L"Пуск", L"Play"));
}

void updateLabels() {
    struct Caption {int id; const wchar_t *ru, *en;};
    static const Caption captions[] = {
        {OpenLog, L"Открыть лог", L"Open log"},
        {OpenTrip, L"Папка поездки", L"Trip folder"},
        {OpenCameras, L"Загрузить CAM1", L"Load CAM1"},
        {Demo, L"Демо", L"Demo"},
        {Screenshot, L"Кадр PNG", L"Save PNG"},
        {VideoCapture, video.active() ? L"Стоп MP4" : L"Запись MP4", video.active() ? L"Stop MP4" : L"Record MP4"},
        {UsbDisplay, L"USB-экран", L"USB display"},
        {Back, L"−10 с", L"−10 s"},
        {Forward, L"+10 с", L"+10 s"},
        {Amber, L"Янтарные стрелки", L"Amber turn arrows"},
        {Streets, L"Улицы", L"Streets"},
        {Cameras, L"Камеры", L"Cameras"},
        {Language, L"English", L"Русский"},
    };
    for (const auto &c : captions) SetWindowTextW(child(c.id), tr(c.ru,c.en));
    SetWindowTextW(child(Play), playing ? tr(L"Пауза", L"Pause") : tr(L"Пуск", L"Play"));
}

void togglePlay() {
    if (!playing && replay.position() >= replay.duration()) replay.seek(0);
    play(!playing);
    refresh();
}

constexpr wchar_t logFolderKey[] = L"LastLogFolder";
constexpr wchar_t cameraFolderKey[] = L"LastCameraFolder";
constexpr wchar_t logPathKey[] = L"LastLogPath";
constexpr wchar_t cameraPathKey[] = L"LastCameraPath";

std::filesystem::path readInputPath(const wchar_t *key) {
    wchar_t saved[32768]{};
    DWORD bytes = sizeof(saved);
    if (RegGetValueW(HKEY_CURRENT_USER, settingsKey, key, RRF_RT_REG_SZ,
                     nullptr, saved, &bytes) != ERROR_SUCCESS) return {};
    return saved;
}

void writeInputPath(const wchar_t *key, const std::filesystem::path &path) {
    RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, key, REG_SZ,
                    path.c_str(), DWORD((path.native().size() + 1) * sizeof(wchar_t)));
}

void rememberInput(const std::filesystem::path &path, bool isCamera, bool isFolder) {
    std::error_code error;
    const auto absolutePath = std::filesystem::absolute(path, error);
    if (error) return;
    writeInputPath(isCamera ? cameraPathKey : logPathKey, absolutePath);
    const auto folder = isFolder ? absolutePath : absolutePath.parent_path();
    if (!folder.empty()) writeInputPath(isCamera ? cameraFolderKey : logFolderKey, folder);
}

std::filesystem::path inputDialog(const wchar_t *key, bool pickFolder = false) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(dialog.GetAddressOf())))) return {};
    DWORD options = 0;
    if (FAILED(dialog->GetOptions(&options))) return {};
    options |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR;
    options |= pickFolder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST;
    if (FAILED(dialog->SetOptions(options))) return {};

    if (pickFolder) {
        dialog->SetTitle(tr(L"Выберите папку с CAN-логами поездки", L"Select a folder containing CAN logs"));
    } else if (key == cameraFolderKey) {
        const COMDLG_FILTERSPEC filter{tr(L"База CAM1 (*.bin)", L"CAM1 database (*.bin)"), L"*.bin"};
        dialog->SetFileTypes(1, &filter);
    } else {
        const COMDLG_FILTERSPEC filters[]{
            {tr(L"CAN-лог (*.txt)", L"CAN log (*.txt)"), L"*.txt"},
            {tr(L"Все файлы", L"All files"), L"*.*"},
        };
        dialog->SetFileTypes(static_cast<UINT>(std::size(filters)), filters);
    }

    const auto saved = readInputPath(key);
    std::error_code error;
    if (std::filesystem::is_directory(saved, error)) {
        ComPtr<IShellItem> folder;
        if (SUCCEEDED(SHCreateItemFromParsingName(saved.c_str(), nullptr, IID_PPV_ARGS(folder.GetAddressOf()))))
            dialog->SetFolder(folder.Get());
    }
    if (FAILED(dialog->Show(mainWindow))) return {};
    ComPtr<IShellItem> item;
    PWSTR selected = nullptr;
    if (FAILED(dialog->GetResult(&item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &selected))) return {};
    std::filesystem::path path(selected);
    CoTaskMemFree(selected);
    return path;
}

std::filesystem::path folderDialog(const wchar_t *title) {
    BROWSEINFOW dialog{};
    dialog.hwndOwner = mainWindow;
    dialog.lpszTitle = title;
    dialog.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    const auto folder = SHBrowseForFolderW(&dialog);
    if (!folder) return {};
    wchar_t path[MAX_PATH]{};
    const bool result = SHGetPathFromIDListW(folder, path);
    CoTaskMemFree(folder);
    return result ? std::filesystem::path(path) : std::filesystem::path{};
}

bool isCameraPath(const std::filesystem::path &path) {
    auto extension = path.extension().wstring();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](wchar_t c) { return static_cast<wchar_t>(towlower(c)); });
    std::error_code error;
    return extension == L".bin" && !std::filesystem::is_directory(path, error);
}

bool openPath(const std::filesystem::path &path, bool forceCamera = false) {
    if (path.empty()) return false;
    const bool isCamera = forceCamera || isCameraPath(path);
    const bool opened = isCamera ? replay.openCameras(path) : replay.open(path);
    if (opened) {
        std::error_code error;
        rememberInput(path, isCamera, !isCamera && std::filesystem::is_directory(path, error));
        if (!isCamera) play(true);
    } else {
        const wchar_t *message = isCamera
            ? tr(L"Не удалось прочитать базу формата CAM1.", L"Could not read the CAM1 camera database.")
            : tr(L"В файле или папке нет читаемых CAN-кадров.", L"No readable CAN frames in the selected file or folder.");
        MessageBoxW(mainWindow, message, L"HUD P4", MB_ICONWARNING);
    }
    refresh();
    return opened;
}

void restoreInputs(bool logOpened, bool camerasOpened) {
    std::error_code error;
    if (!camerasOpened) {
        const auto saved = readInputPath(cameraPathKey);
        if (!std::filesystem::is_regular_file(saved, error) || !replay.openCameras(saved)) {
            wchar_t executable[32768]{};
            const auto length = GetModuleFileNameW(nullptr, executable, std::size(executable));
            if (length && length < std::size(executable)) {
                const auto bundled = std::filesystem::path(executable).parent_path() / L"cams.bin";
                if (std::filesystem::is_regular_file(bundled, error)) replay.openCameras(bundled);
            }
        }
    }
    if (!logOpened) {
        const auto saved = readInputPath(logPathKey);
        if ((std::filesystem::is_regular_file(saved, error) || std::filesystem::is_directory(saved, error))
            && replay.open(saved)) play(true);
    }
}

void moveBy(int ms) {
    auto position = std::clamp<int64_t>(int64_t(replay.position()) + ms, 0, replay.duration());
    replay.seek(static_cast<uint32_t>(position));
    lastTick = GetTickCount64();
    refresh();
}

void captureError() {
    MessageBoxW(mainWindow, tr(L"Не удалось записать файл.", L"Could not write the file."), L"HUD P4", MB_ICONWARNING);
}

std::filesystem::path captureFile(const wchar_t *extension) {
    static std::filesystem::path folder;
    if (folder.empty()) {
        wchar_t saved[MAX_PATH]{};
        DWORD bytes = sizeof(saved);
        if (RegGetValueW(HKEY_CURRENT_USER, settingsKey, L"CaptureFolder", RRF_RT_REG_SZ,
                         nullptr, saved, &bytes) == ERROR_SUCCESS) folder = saved;
    }
    std::error_code error;
    if (!std::filesystem::is_directory(folder, error)) {
        folder = folderDialog(tr(L"Папка для кадров и видео", L"Screenshot and video folder"));
        if (folder.empty()) return {};
        RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, L"CaptureFolder", REG_SZ,
                        folder.c_str(), DWORD((folder.native().size()+1)*sizeof(wchar_t)));
    }
    SYSTEMTIME time{};
    GetLocalTime(&time);
    wchar_t stamp[64];
    swprintf(stamp, std::size(stamp), L"HUD_%04u%02u%02u_%02u%02u%02u_%03u",
             time.wYear,time.wMonth,time.wDay,time.wHour,time.wMinute,time.wSecond,time.wMilliseconds);
    for (unsigned suffix = 0;; ++suffix) {
        std::wstring name = stamp;
        if (suffix) name += L"_" + std::to_wstring(suffix);
        auto path = folder / (name + extension);
        HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) { CloseHandle(file); return path; }
        if (GetLastError() != ERROR_FILE_EXISTS) { captureError(); folder.clear();
            RegDeleteKeyValueW(HKEY_CURRENT_USER, settingsKey, L"CaptureFolder"); return {}; }
    }
}

void save() {
    const bool resume = playing;
    play(false);
    auto path = captureFile(L".png");
    if (!path.empty() && !capture::png(path, replay.pixels())) {
        DeleteFileW(path.c_str());
        captureError();
    }
    play(resume);
}

void toggleVideo() {
    if (video.active()) {
        if (!video.stop()) captureError();
    } else {
        auto path = captureFile(L".mp4");
        if (path.empty()) return;
        if (!video.begin(path, replay.preferences.fps) || !video.append(replay.pixels())) {
            video.stop();
            DeleteFileW(path.c_str());
            captureError();
        }
    }
    updateLabels();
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

RECT previewFrame(const RECT &surface) {
    const int availableWidth = surface.right - surface.left;
    const int availableHeight = surface.bottom - surface.top;
    int width = std::min(availableWidth, Replay::width);
    int height = std::min(availableHeight, Replay::height);
    if (width <= 0 || height <= 0) return {};
    if (width * Replay::height > height * Replay::width)
        width = height * Replay::width / Replay::height;
    else
        height = width * Replay::height / Replay::width;
    const int x = surface.left + (availableWidth - width) / 2;
    const int y = surface.top + (availableHeight - height) / 2;
    return {x, y, x + width, y + height};
}

void paint(HWND hwnd) {
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(hwnd, &ps);
    const RECT surface = hudSurface(hwnd);
    const RECT preview = previewFrame(surface);
    if (!IsRectEmpty(&preview)) {
        const int x = preview.left, y = preview.top;
        const int w = preview.right - preview.left, h = preview.bottom - preview.top;
        // Only letterbox margins are cleared. The completed frame covers the interior.
        const RECT margins[] = {{0,surface.top,surface.right,y}, {0,y+h,surface.right,surface.bottom},
                                {0,y,x,y+h}, {x+w,y,surface.right,y+h}};
        for (const RECT &margin : margins)
            if (!IsRectEmpty(&margin)) FillRect(dc, &margin, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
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
        const auto *bitmap = reinterpret_cast<const BITMAPINFO *>(&info);
        if (w == Replay::width && h == Replay::height) {
            SetDIBitsToDevice(dc, x, y, w, h, 0, 0, 0, Replay::height,
                              replay.pixels(), bitmap, DIB_RGB_COLORS);
        } else {
            SetStretchBltMode(dc, HALFTONE);
            SetBrushOrgEx(dc, 0, 0, nullptr);
            StretchDIBits(dc, x, y, w, h, 0, 0, Replay::width, Replay::height,
                          replay.pixels(), bitmap, DIB_RGB_COLORS, SRCCOPY);
        }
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
    } else if (lastUsbStatus != usbScreen.statusText(replay.preferences.english)) refresh(false,false);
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
            control(OpenLog, L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP);
            control(OpenTrip, L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP);
            control(OpenCameras, L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP);
            control(Demo, L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP);
            control(VideoCapture, L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP);
            control(Screenshot, L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP);
            control(UsbDisplay, L"BUTTON", L"", BS_AUTOCHECKBOX | WS_TABSTOP);
            control(Language, L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP);
            control(Play, L"BUTTON", tr(L"Пауза", L"Pause"), BS_PUSHBUTTON | WS_TABSTOP);
            control(Back, L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP);
            control(Forward, L"BUTTON", L"", BS_PUSHBUTTON | WS_TABSTOP);
            control(Rate, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP);
            for (const auto *label : {L"×0.25", L"×0.5", L"×1", L"×2", L"×4", L"×8", L"×16"})
                SendMessageW(child(Rate), CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
            SendMessageW(child(Rate), CB_SETCURSEL, 2, 0);
            control(Amber, L"BUTTON", L"", BS_AUTOCHECKBOX | WS_TABSTOP);
            control(Streets, L"BUTTON", L"", BS_AUTOCHECKBOX | WS_TABSTOP);
            control(Cameras, L"BUTTON", L"", BS_AUTOCHECKBOX | WS_TABSTOP);
            SendMessageW(child(Amber), BM_SETCHECK, replay.preferences.amber ? BST_CHECKED : BST_UNCHECKED, 0);
            SendMessageW(child(Streets), BM_SETCHECK, BST_CHECKED, 0);
            SendMessageW(child(Cameras), BM_SETCHECK, BST_CHECKED, 0);
            control(Timeline, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP);
            SendMessageW(child(Timeline), TBM_SETRANGE, TRUE, MAKELPARAM(0, timelineMax));
            statusBar = control(0, L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS);
            updateLabels();
            DragAcceptFiles(hwnd, TRUE);
            play(true);
            SetTimer(hwnd, 1, 1000 / replay.preferences.fps, nullptr);
            return 0;
        }
        case WM_SIZE: layout(LOWORD(l), HIWORD(l)); return 0;
        case WM_GETMINMAXINFO: {
            auto *minimum = reinterpret_cast<MINMAXINFO *>(l);
            minimum->ptMinTrackSize = {950, 330};
            return 0;
        }
        case WM_ERASEBKGND: {
            HDC dc = reinterpret_cast<HDC>(w);
            const RECT surface = hudSurface(hwnd);
            const int saved = SaveDC(dc);
            if (!saved) return 0;
            ExcludeClipRect(dc, surface.left, surface.top, surface.right, surface.bottom);
            DefWindowProcW(hwnd, message, w, l);
            RestoreDC(dc, saved);
            return 1;
        }
        case WM_PAINT: paint(hwnd); return 0;
        case WM_TIMER:
            timer();
            if (video.active() && !video.append(replay.pixels())) {
                video.stop(); updateLabels(); captureError();
            }
            return 0;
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
                case OpenLog: openPath(inputDialog(logFolderKey)); break;
                case OpenTrip: openPath(inputDialog(logFolderKey, true)); break;
                case OpenCameras: openPath(inputDialog(cameraFolderKey), true); break;
                case Language: {
                    replay.preferences.english = !replay.preferences.english;
                    DWORD value = replay.preferences.english;
                    RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, L"English", REG_DWORD, &value, sizeof(value));
                    updateLabels();
                    replay.redraw();
                    refresh();
                    break;
                }
                case Demo: replay.demo(); play(true); refresh(); break;
                case Play: togglePlay(); break;
                case Back: moveBy(-10000); break;
                case Forward: moveBy(10000); break;
                case Screenshot: save(); break;
                case VideoCapture: toggleVideo(); break;
                case UsbDisplay:
                    if (SendMessageW(child(UsbDisplay), BM_GETCHECK, 0, 0) == BST_CHECKED) {
                        if (!usbScreen.start(replay.preferences.fps, replay.preferences.quality)) {
                            SendMessageW(child(UsbDisplay), BM_SETCHECK, BST_UNCHECKED, 0);
                            MessageBoxW(mainWindow, tr(L"Не удалось запустить вывод по USB.", L"Could not start USB output."), L"HUD P4", MB_ICONWARNING);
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
            if (!video.stop()) captureError();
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
    loadLanguage();
    if (!replay.begin()) return 1;
    WNDCLASSW cls{};
    cls.lpfnWndProc = windowProc;
    cls.hInstance = instance;
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    cls.lpszClassName = L"HudP4Simulator";
    if (!RegisterClassW(&cls)) return 1;
    HWND window = CreateWindowExW(0, cls.lpszClassName, hudConfig::isMqb ? L"HUD P4 Simulator 2.9.3 · MQB" : L"HUD P4 Simulator 2.9.3 · MLB Evo",
                                  WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                                  1320, 680, nullptr, nullptr, instance, nullptr);
    if (!window) return 1;
    bool logOpened = false, camerasOpened = false;
    int count = 0;
    LPWSTR *args = CommandLineToArgvW(GetCommandLineW(), &count);
    if (args) {
        for (int i = 1; i < count; ++i) {
            const std::filesystem::path path(args[i]);
            if (isCameraPath(path)) camerasOpened |= openPath(path, true);
            else logOpened |= openPath(path);
        }
        LocalFree(args);
    }
    restoreInputs(logOpened, camerasOpened);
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
