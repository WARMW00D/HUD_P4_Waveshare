#include "UsbScreen.h"
#include "TrofeoProtocol.h"
#include <setupapi.h>
extern "C" {
#include <hidsdi.h>
}
#include <wincodec.h>
#include <algorithm>
#include <chrono>
#include <memory>
#include <string>
#include <utility>

namespace {
using namespace trofeoProtocol;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
constexpr unsigned width = hudConfig::width, height = hudConfig::height;

struct HandleCloser {
    void operator()(HANDLE h) const { if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h); }
};
using WinHandle = std::unique_ptr<void, HandleCloser>;

template<typename T> struct Com {
    T *ptr = nullptr;
    Com() = default;
    Com(const Com &) = delete;
    Com &operator=(const Com &) = delete;
    ~Com() { if (ptr) ptr->Release(); }
    T *operator->() const { return ptr; }
};

struct ComApartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~ComApartment() { if (SUCCEEDED(result)) CoUninitialize(); }
};

struct Device {
    WinHandle file;
    USHORT inputLength = 0, outputLength = 0;
};

WinHandle openHid(const wchar_t *path, DWORD access) {
    WinHandle h(CreateFileW(path, access, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr));
    if (h.get() == INVALID_HANDLE_VALUE) h.reset();
    return h;
}

std::vector<Device> screens(bool &found) {
    GUID hid{};
    HidD_GetHidGuid(&hid);
    const HDEVINFO list = SetupDiGetClassDevsW(&hid, nullptr, nullptr,
                                              DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (list == INVALID_HANDLE_VALUE) return {};
    struct DeviceList {
        HDEVINFO handle;
        ~DeviceList() { SetupDiDestroyDeviceInfoList(handle); }
    } guard{list};

    std::vector<Device> devices;
    SP_DEVICE_INTERFACE_DATA data{};
    data.cbSize = sizeof(data);
    for (DWORD index = 0; SetupDiEnumDeviceInterfaces(list, nullptr, &hid, index, &data); ++index) {
        DWORD size = 0;
        SetupDiGetDeviceInterfaceDetailW(list, &data, nullptr, 0, &size, nullptr);
        if (!size) continue;
        std::vector<uint8_t> storage(size);
        auto *detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W *>(storage.data());
        detail->cbSize = sizeof(*detail);
        if (!SetupDiGetDeviceInterfaceDetailW(list, &data, detail, size, nullptr, nullptr)) continue;
        auto query = openHid(detail->DevicePath, 0);
        HIDD_ATTRIBUTES attr{};
        attr.Size = sizeof(attr);
        if (!query || !HidD_GetAttributes(query.get(), &attr) || attr.VendorID != vid || attr.ProductID != pid)
            continue;
        found = true;
        PHIDP_PREPARSED_DATA parsed = nullptr;
        if (!HidD_GetPreparsedData(query.get(), &parsed)) continue;
        HIDP_CAPS caps{};
        const auto ok = HidP_GetCaps(parsed, &caps) == HIDP_STATUS_SUCCESS;
        HidD_FreePreparsedData(parsed);
        if (!ok || caps.InputReportByteLength < 21 || caps.OutputReportByteLength != blockSize + 1)
            continue;
        auto file = openHid(detail->DevicePath, GENERIC_READ | GENERIC_WRITE);
        if (file) devices.push_back({std::move(file), caps.InputReportByteLength, caps.OutputReportByteLength});
    }
    return devices;
}

bool transfer(HANDLE device, HANDLE event, HANDLE stop, bool write, uint8_t *buffer, DWORD size,
              DWORD timeout, DWORD &done) {
    if (WaitForSingleObject(stop, 0) == WAIT_OBJECT_0) return false;
    ResetEvent(event);
    OVERLAPPED op{};
    op.hEvent = event;
    done = 0;
    const BOOL immediate = write ? WriteFile(device, buffer, size, &done, &op) :
                                   ReadFile(device, buffer, size, &done, &op);
    if (immediate) return true;
    if (GetLastError() != ERROR_IO_PENDING) return false;

    HANDLE events[]{stop, event};
    if (WaitForMultipleObjects(2, events, FALSE, timeout) == WAIT_OBJECT_0 + 1)
        return GetOverlappedResult(device, &op, &done, FALSE);
    CancelIoEx(device, &op);
    GetOverlappedResult(device, &op, &done, TRUE);
    return false;
}

bool send(const Device &d, HANDLE event, HANDLE stop, std::vector<uint8_t> &report, DWORD timeout) {
    DWORD written = 0;
    return transfer(d.file.get(), event, stop, true, report.data(), d.outputLength, timeout, written) &&
           written == d.outputLength;
}

bool connectScreen(const Device &d, HANDLE event, HANDLE stop, std::vector<uint8_t> &out) {
    out.assign(d.outputLength, 0);
    HidD_FlushQueue(d.file.get());
    handshake(out.data() + 1);  // Windows includes report ID 0; the P4 sees the payload directly.
    if (!send(d, event, stop, out, 700) ||
        WaitForSingleObject(stop, 200) != WAIT_TIMEOUT) return false;

    std::vector<uint8_t> input(d.inputLength);
    DWORD read = 0;
    return transfer(d.file.get(), event, stop, false, input.data(), d.inputLength, 4500, read) &&
           read >= 1 && input[0] == 0 && handshakeOk(input.data() + 1, read - 1);
}

class JpegEncoder {
public:
    bool begin() {
        return SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                          IID_IWICImagingFactory, reinterpret_cast<void **>(&factory.ptr)));
    }

    bool encode(const std::vector<lv_color_t> &pixels, unsigned quality, std::vector<uint8_t> &jpeg) {
        size_t pos = 0;
        for (const auto color : pixels) {
            bgr[pos++] = color.ch.blue * 255 / 31;
            bgr[pos++] = color.ch.green * 255 / 63;
            bgr[pos++] = color.ch.red * 255 / 31;
        }

        Com<IStream> stream;
        Com<IWICBitmapEncoder> encoder;
        Com<IWICBitmapFrameEncode> frame;
        Com<IPropertyBag2> options;
        if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream.ptr)) ||
            FAILED(factory->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &encoder.ptr)) ||
            FAILED(encoder->Initialize(stream.ptr, WICBitmapEncoderNoCache)) ||
            FAILED(encoder->CreateNewFrame(&frame.ptr, &options.ptr)) || !options.ptr) return false;

        wchar_t qualityName[] = L"ImageQuality";
        PROPBAG2 prop{};
        prop.pstrName = qualityName;
        VARIANT value{};
        value.vt = VT_R4;
        value.fltVal = quality / 100.0f;
        if (FAILED(options->Write(1, &prop, &value)) ||
            FAILED(frame->Initialize(options.ptr)) || FAILED(frame->SetSize(width, height))) return false;

        WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
        if (FAILED(frame->SetPixelFormat(&format)) || !IsEqualGUID(format, GUID_WICPixelFormat24bppBGR) ||
            FAILED(frame->WritePixels(height, width * 3, static_cast<UINT>(bgr.size()), bgr.data())) ||
            FAILED(frame->Commit()) || FAILED(encoder->Commit())) return false;

        STATSTG stat{};
        LARGE_INTEGER beginning{};
        if (FAILED(stream->Stat(&stat, STATFLAG_NONAME)) || stat.cbSize.QuadPart > bgr.size() ||
            stat.cbSize.QuadPart < 4 || FAILED(stream->Seek(beginning, STREAM_SEEK_SET, nullptr))) return false;
        jpeg.resize(static_cast<size_t>(stat.cbSize.QuadPart));
        ULONG read = 0;
        return SUCCEEDED(stream->Read(jpeg.data(), static_cast<ULONG>(jpeg.size()), &read)) && read == jpeg.size();
    }

private:
    Com<IWICImagingFactory> factory;
    std::vector<uint8_t> bgr = std::vector<uint8_t>(width * height * 3);
};
} // namespace

UsbScreen::~UsbScreen() { stop(); }

bool UsbScreen::start(unsigned fps, unsigned quality) {
    if (enabled()) return true;
    stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!stopEvent) return false;
    try {
        latest.resize(width * height);
        sequence = 0;
        stopping = false;
        status = Status::Waiting;
        worker = std::thread([this, fps, quality] {
            try { run(fps, quality); }
            catch (...) { status = Status::Encoder; }
        });
    } catch (...) {
        stop();
        return false;
    }
    return true;
}

void UsbScreen::stop() {
    if (stopEvent) SetEvent(stopEvent);
    {
        std::lock_guard<std::mutex> lock(frameMutex);
        stopping = true;
    }
    wake.notify_one();
    if (worker.joinable()) worker.join();
    if (stopEvent) CloseHandle(stopEvent);
    stopEvent = nullptr;
    status = Status::Off;
}

void UsbScreen::submit(const lv_color_t *pixels) {
    if (!enabled() || status.load() == Status::Encoder) return;
    {
        std::lock_guard<std::mutex> lock(frameMutex);
        std::copy_n(pixels, latest.size(), latest.begin());
        ++sequence;
    }
    wake.notify_one();
}

const wchar_t *UsbScreen::statusText(bool english) const {
    switch (status.load()) {
        case Status::Off: return L"";
        case Status::Waiting: return english ? L"USB: waiting for Thermalright" : L"USB: ожидание Thermalright";
        case Status::Busy: return english ? L"USB: display unavailable or busy" : L"USB: экран недоступен или занят";
        case Status::Handshake: return english ? L"USB: handshake timed out" : L"USB: нет ответа на handshake";
        case Status::Ready: return english ? L"USB: Thermalright connected" : L"USB: Thermalright подключён";
        case Status::Transfer: return english ? L"USB: reconnecting" : L"USB: переподключение";
        case Status::Encoder: return english ? L"USB: JPEG error" : L"USB: ошибка JPEG";
    }
    return L"";
}

void UsbScreen::run(unsigned fps, unsigned quality) {
    ComApartment apartment;
    JpegEncoder encoder;
    WinHandle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (FAILED(apartment.result) || !event || !encoder.begin()) { status = Status::Encoder; return; }
    const auto period = std::chrono::milliseconds(1000 / std::clamp(fps, 1u, 25u));
    std::vector<lv_color_t> pixels(width * height);
    std::vector<uint8_t> jpeg, report;
    for (;;) {
        if (WaitForSingleObject(stopEvent, 0) == WAIT_OBJECT_0) return;
        bool found = false;
        auto candidates = screens(found);
        Device device;
        for (auto &candidate : candidates) {
            if (WaitForSingleObject(stopEvent, 0) == WAIT_OBJECT_0) return;
            if (connectScreen(candidate, event.get(), stopEvent, report)) {
                device = std::move(candidate);
                break;
            }
        }
        if (!device.file) {
            status = !found ? Status::Waiting : candidates.empty() ? Status::Busy : Status::Handshake;
            if (WaitForSingleObject(stopEvent, 900) != WAIT_TIMEOUT) return;
            continue;
        }
        candidates.clear();
        status = Status::Ready;

        uint64_t sent = 0;
        auto due = Clock::now();
        for (;;) {
            const auto delay = std::chrono::duration_cast<std::chrono::milliseconds>(due - Clock::now());
            if (delay.count() > 0 && WaitForSingleObject(stopEvent, static_cast<DWORD>(delay.count())) != WAIT_TIMEOUT)
                return;
            bool repaint = false;
            {
                std::unique_lock<std::mutex> lock(frameMutex);
                wake.wait_for(lock, 1s, [&] { return stopping || sequence != sent; });
                if (stopping) return;
                if (!sequence) continue;
                repaint = sequence != sent;
                if (repaint) {
                    std::copy(latest.begin(), latest.end(), pixels.begin());
                    sent = sequence;
                }
            }
            due = Clock::now() + period;
            // When paused the cached JPEG doubles as a connection check.
            if (repaint && !encoder.encode(pixels, quality, jpeg)) { status = Status::Encoder; return; }
            Frame frame(jpeg.data(), static_cast<uint32_t>(jpeg.size()));
            bool ok = true;
            while (frame.next(report.data() + 1)) {
                if (!send(device, event.get(), stopEvent, report, 700)) { ok = false; break; }
            }
            if (!ok) { status = Status::Transfer; break; }
        }
        if (WaitForSingleObject(stopEvent, 500) != WAIT_TIMEOUT) return;
    }
}
