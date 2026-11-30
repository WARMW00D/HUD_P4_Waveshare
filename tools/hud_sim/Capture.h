#pragma once
#include "Replay.h"
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

namespace capture {
using Microsoft::WRL::ComPtr;
constexpr UINT width = Replay::width, height = Replay::height;

inline bool png(const std::filesystem::path &path, const lv_color_t *pixels) {
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(factory.GetAddressOf()))) ||
        FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) ||
        FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) ||
        FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) ||
        FAILED(encoder->CreateNewFrame(&frame, nullptr)) || FAILED(frame->Initialize(nullptr)) ||
        FAILED(frame->SetSize(width, height))) return false;
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    if (FAILED(frame->SetPixelFormat(&format)) || !IsEqualGUID(format, GUID_WICPixelFormat24bppBGR)) return false;
    std::vector<BYTE> bgr(width * height * 3);
    auto out = bgr.begin();
    for (UINT i = 0; i < width * height; ++i) {
        const auto c = pixels[i].ch;
        *out++ = c.blue * 255 / 31;
        *out++ = c.green * 255 / 63;
        *out++ = c.red * 255 / 31;
    }
    return SUCCEEDED(frame->WritePixels(height, width * 3, UINT(bgr.size()), bgr.data())) &&
           SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit());
}

class Video {
    ComPtr<IMFSinkWriter> writer;
    DWORD stream = 0;
    ULONGLONG start = 0;
    LONGLONG last = -1, interval = 0;

    bool mediaType(ComPtr<IMFMediaType> &type, REFGUID subtype, UINT fps) {
        return SUCCEEDED(MFCreateMediaType(&type)) &&
               SUCCEEDED(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video)) &&
               SUCCEEDED(type->SetGUID(MF_MT_SUBTYPE, subtype)) &&
               SUCCEEDED(type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive)) &&
               SUCCEEDED(MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, width, height)) &&
               SUCCEEDED(MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, fps, 1)) &&
               SUCCEEDED(MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
    }
public:
    bool active() const { return writer.Get() != nullptr; }
    bool begin(const std::filesystem::path &path, UINT fps) {
        if (!fps || FAILED(MFStartup(MF_VERSION))) return false;
        ComPtr<IMFMediaType> output, input;
        if (FAILED(MFCreateSinkWriterFromURL(path.c_str(), nullptr, nullptr, &writer)) ||
            !mediaType(output, MFVideoFormat_H264, fps) ||
            FAILED(output->SetUINT32(MF_MT_AVG_BITRATE, 4000000)) ||
            FAILED(writer->AddStream(output.Get(), &stream)) ||
            !mediaType(input, MFVideoFormat_NV12, fps) ||
            FAILED(writer->SetInputMediaType(stream, input.Get(), nullptr)) ||
            FAILED(writer->BeginWriting())) {
            writer.Reset();
            MFShutdown();
            return false;
        }
        start = GetTickCount64();
        last = -1;
        interval = 10000000 / fps;
        return true;
    }
    bool append(const lv_color_t *pixels) {
        LONGLONG time = last < 0 ? 0 : (GetTickCount64() - start) * 10000;
        if (time == last) return true;
        constexpr DWORD size = width * height * 3 / 2;
        ComPtr<IMFMediaBuffer> buffer;
        ComPtr<IMFSample> sample;
        BYTE *data = nullptr;
        if (FAILED(MFCreateMemoryBuffer(size, &buffer)) ||
            FAILED(buffer->Lock(&data, nullptr, nullptr))) return false;
        // Top-down NV12, limited-range BT.601 with chroma averaged over each 2x2 block.
        for (UINT y = 0; y < height; y += 2) {
            for (UINT x = 0; x < width; x += 2) {
                int u = 0, v = 0;
                for (UINT j = 0; j < 2; ++j) for (UINT k = 0; k < 2; ++k) {
                    const UINT i = (y+j)*width+x+k;
                    const auto c = pixels[i].ch;
                    int r = c.red*255/31, g = c.green*255/63, b = c.blue*255/31;
                    data[i] = 16 + ((66*r + 129*g + 25*b + 128) >> 8);
                    u += -38*r - 74*g + 112*b;
                    v += 112*r - 94*g - 18*b;
                }
                const UINT uv = width*height + y/2*width + x;
                data[uv] = 128 + ((u+512) >> 10);
                data[uv+1] = 128 + ((v+512) >> 10);
            }
        }
        if (FAILED(buffer->Unlock()) || FAILED(buffer->SetCurrentLength(size)) ||
            FAILED(MFCreateSample(&sample)) || FAILED(sample->AddBuffer(buffer.Get())) ||
            FAILED(sample->SetSampleTime(time)) || FAILED(sample->SetSampleDuration(interval)) ||
            FAILED(writer->WriteSample(stream, sample.Get()))) return false;
        last = time;
        return true;
    }
    bool stop() {
        if (!active()) return true;
        HRESULT result = writer->Finalize();
        writer.Reset();
        MFShutdown();
        return SUCCEEDED(result);
    }
};
}
