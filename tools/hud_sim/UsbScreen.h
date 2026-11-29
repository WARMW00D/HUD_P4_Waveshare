#pragma once
#include <lvgl.h>
#include <windows.h>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

class UsbScreen {
public:
    ~UsbScreen();
    bool start(unsigned fps, unsigned quality);
    void stop();
    bool enabled() const { return worker.joinable(); }
    void submit(const lv_color_t *pixels);
    const wchar_t *statusText(bool english) const;

private:
    enum class Status { Off, Waiting, Busy, Handshake, Ready, Transfer, Encoder };
    void run(unsigned fps, unsigned quality);

    std::atomic<Status> status{Status::Off};
    std::thread worker;
    HANDLE stopEvent = nullptr;
    std::mutex frameMutex;
    std::condition_variable wake;
    std::vector<lv_color_t> latest;
    uint64_t sequence = 0;
    bool stopping = false;
};
