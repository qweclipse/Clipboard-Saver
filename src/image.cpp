
#include "core.h"
#include "diagnostics.h"
#include <shlwapi.h>
#include <wrl/implements.h>
#include <cstring>

namespace cs {
namespace {
void checkWic(HRESULT status, const wchar_t* operation) {
    if (FAILED(status)) journalEvent(LogLevel::Error, "WIC", "Image operation failed", static_cast<DWORD>(status));
    check(status, operation);
}
constexpr unsigned maxPixels = 100'000'000;
void validateSize(unsigned width, unsigned height) {
    if (!width || !height || static_cast<uint64_t>(width) * height > maxPixels)
        throw Error(tr(S::ImageDimensionsLimit));
}
template <class T>
T read(const std::vector<BYTE>& bytes, size_t offset) {
    if (offset > bytes.size() || sizeof(T) > bytes.size() - offset)
        throw Error(tr(S::BadDibHeader));
    T value{};
    memcpy(&value, bytes.data() + offset, sizeof value);
    return value;
}
ComPtr<IWICBitmapSource> decodeWic(IWICImagingFactory* factory, const std::vector<BYTE>& bytes, bool copy) {
    if (bytes.empty() || bytes.size() > UINT_MAX) throw Error(tr(S::ImageSizeInvalid));
    ComPtr<IStream> stream;
    if (copy) {
        stream.Attach(SHCreateMemStream(bytes.data(), static_cast<UINT>(bytes.size())));
        if (!stream) throw std::bad_alloc();
    } else {
        ComPtr<IWICStream> buffer;
        checkWic(factory->CreateStream(&buffer), tr(S::ImageStream));
        checkWic(buffer->InitializeFromMemory(const_cast<BYTE*>(bytes.data()), static_cast<UINT>(bytes.size())),
            tr(S::ReadImageStream));
        stream = buffer;
    }
    ComPtr<IWICBitmapDecoder> decoder;
    checkWic(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder),
        tr(S::ReadImage));
    ComPtr<IWICBitmapFrameDecode> frame;
    checkWic(decoder->GetFrame(0, &frame), tr(S::ReadFrame));
    UINT width{}, height{};
    checkWic(frame->GetSize(&width, &height), tr(S::ImageResolution));
    validateSize(width, height);
    return frame;
}
class DibSource : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                                        IWICBitmapSource> {
    const BYTE* pixels{};
    UINT width{}, height{};
    bool topDown{}, rgba{};
public:
    DibSource(const BYTE* pixels, UINT width, UINT height, bool topDown, bool rgba)
        : pixels(pixels), width(width), height(height), topDown(topDown), rgba(rgba) {}
    HRESULT STDMETHODCALLTYPE GetSize(UINT* w, UINT* h) override {
        if (!w || !h) return E_INVALIDARG;
        *w = width;
        *h = height;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPixelFormat(WICPixelFormatGUID* format) override {
        if (!format) return E_INVALIDARG;
        *format = rgba ? GUID_WICPixelFormat32bppBGRA : GUID_WICPixelFormat32bppBGR;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetResolution(double* x, double* y) override {
        if (!x || !y) return E_INVALIDARG;
        *x = *y = 96.0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE CopyPalette(IWICPalette*) override { return WINCODEC_ERR_PALETTEUNAVAILABLE; }
    HRESULT STDMETHODCALLTYPE CopyPixels(const WICRect* rect, UINT stride, UINT bytes, BYTE* out) override {
        WICRect r = rect ? *rect : WICRect{0, 0, static_cast<INT>(width), static_cast<INT>(height)};
        if (!out || r.X < 0 || r.Y < 0 || r.Width <= 0 || r.Height <= 0 ||
            static_cast<uint64_t>(r.X) + r.Width > width || static_cast<uint64_t>(r.Y) + r.Height > height)
            return E_INVALIDARG;
        const auto rowBytes = 4u * r.Width;
        if (stride < rowBytes || static_cast<uint64_t>(stride) * (r.Height - 1) + rowBytes > bytes)
            return E_INVALIDARG;
        for (int row = 0; row < r.Height; ++row) {
            UINT y = static_cast<UINT>(r.Y + row);
            auto offset = (static_cast<size_t>(topDown ? y : height - 1 - y) * width + r.X) * 4;
            memcpy(out + static_cast<size_t>(row) * stride, pixels + offset, rowBytes);
        }
        return S_OK;
    }
};
ComPtr<IWICBitmapSource> decodeDib(IWICImagingFactory* factory, const std::vector<BYTE>& bytes) {
    auto size = read<DWORD>(bytes, 0);
    if (size != 12 && size != 40 && size != 52 && size != 56 && size != 108 && size != 124)
        throw Error(tr(S::DibHeaderUnsupported));
    if (bytes.size() < size) throw Error(tr(S::DibHeaderIncomplete));
    size_t offset = size;
    BITMAPINFOHEADER header{};
    if (size == 12) {
        auto core = read<BITMAPCOREHEADER>(bytes, 0);
        validateSize(core.bcWidth, core.bcHeight);
        if (core.bcBitCount <= 8) offset += (size_t(1) << core.bcBitCount) * sizeof(RGBTRIPLE);
    } else {
        header = read<BITMAPINFOHEADER>(bytes, 0);
        if (header.biWidth <= 0 || header.biHeight == LONG_MIN || header.biPlanes != 1)
            throw Error(tr(S::InvalidDib));
        unsigned height = static_cast<unsigned>(std::abs(header.biHeight));
        unsigned width = static_cast<unsigned>(header.biWidth);
        validateSize(width, height);
        if (size == 40 && header.biCompression == BI_BITFIELDS) offset += 12;
        if (size == 40 && header.biCompression == 6) offset += 16;
        if (header.biBitCount <= 8 && header.biBitCount)
            offset += std::min<DWORD>(header.biClrUsed ? header.biClrUsed : 1u << header.biBitCount,
                                      1u << header.biBitCount) * sizeof(RGBQUAD);
        else offset += static_cast<size_t>(header.biClrUsed) * sizeof(RGBQUAD);

        // Packed V5 DIB profiles, when present, precede the image bits in clipboard data.
        if (size == 124) {
            const auto v5 = read<BITMAPV5HEADER>(bytes, 0);
            if (v5.bV5CSType == PROFILE_LINKED)
                throw Error(tr(S::LinkedDibProfile));
            if (v5.bV5CSType == PROFILE_EMBEDDED && v5.bV5ProfileSize && v5.bV5ProfileData == offset)
                offset += v5.bV5ProfileSize;
        }

        bool fields = header.biCompression == BI_BITFIELDS || header.biCompression == 6;
        bool standardMasks = fields && read<DWORD>(bytes, 40) == 0x00ff0000 &&
            read<DWORD>(bytes, 44) == 0x0000ff00 && read<DWORD>(bytes, 48) == 0x000000ff;
        DWORD alpha = fields && (size >= 56 || header.biCompression == 6) ? read<DWORD>(bytes, 52) : 0;
        if (header.biBitCount == 32 &&
            (header.biCompression == BI_RGB || (standardMasks && (!alpha || alpha == 0xff000000)))) {
            const auto length = static_cast<size_t>(width) * height * 4;
            if (offset > bytes.size() || length > bytes.size() - offset)
                throw Error(tr(S::IncompleteDibPixels));
            auto source = Microsoft::WRL::Make<DibSource>(bytes.data() + offset, width, height,
                header.biHeight < 0, alpha == 0xff000000);
            if (!source) throw std::bad_alloc();
            return source;
        }
    }
    if (offset >= bytes.size()) throw Error(tr(S::MissingDibPixels));
    BITMAPFILEHEADER file{0x4d42, static_cast<DWORD>(sizeof file + bytes.size()), 0, 0,
                          static_cast<DWORD>(sizeof file + offset)};
    std::vector<BYTE> bmp(sizeof file + bytes.size());
    memcpy(bmp.data(), &file, sizeof file);
    memcpy(bmp.data() + sizeof file, bytes.data(), bytes.size());
    return decodeWic(factory, bmp, true);
}
}

ComPtr<IWICImagingFactory> imagingFactory() {
    ComPtr<IWICImagingFactory> factory;
    checkWic(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)),
        tr(S::WicStart));
    return factory;
}
ComPtr<IWICBitmapSource> decodeImage(IWICImagingFactory* factory, const Payload& payload) {
    return payload.dib ? decodeDib(factory, payload.image) : decodeWic(factory, payload.image, false);
}
Preview makePreview(IWICImagingFactory* factory, IWICBitmapSource* source, unsigned maxWidth, unsigned maxHeight,
                    bool keepAlpha) {
    Preview preview;
    checkWic(source->GetSize(&preview.sourceWidth, &preview.sourceHeight), tr(S::PreviewSize));
    double scale = std::min({1.0, double(maxWidth) / preview.sourceWidth, double(maxHeight) / preview.sourceHeight});
    preview.width = std::max(1u, static_cast<unsigned>(preview.sourceWidth * scale));
    preview.height = std::max(1u, static_cast<unsigned>(preview.sourceHeight * scale));
    ComPtr<IWICBitmapScaler> scaler;
    checkWic(factory->CreateBitmapScaler(&scaler), tr(S::MakePreview));
    checkWic(scaler->Initialize(source, preview.width, preview.height, WICBitmapInterpolationModeFant), tr(S::ScaleImage));
    ComPtr<IWICFormatConverter> pixels;
    checkWic(factory->CreateFormatConverter(&pixels), tr(S::PreviewFormat));
    checkWic(pixels->Initialize(scaler.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                             WICBitmapPaletteTypeCustom), tr(S::PreviewColors));
    preview.pixels.resize(static_cast<size_t>(preview.width) * preview.height * 4);
    checkWic(pixels->CopyPixels(nullptr, preview.width * 4, static_cast<UINT>(preview.pixels.size()), preview.pixels.data()),
          tr(S::PreviewPixels));
    if (!keepAlpha) for (size_t i = 0; i < preview.pixels.size(); i += 4) {
        BYTE base = static_cast<BYTE>(255 - preview.pixels[i + 3]);
        for (size_t j = i; j < i + 3; ++j) preview.pixels[j] += base;
    }
    return preview;
}
void encodePng(IWICImagingFactory* factory, IWICBitmapSource* source, const fs::path& path) {
    ComPtr<IStream> stream;
    checkWic(SHCreateStreamOnFileEx(path.c_str(), STGM_WRITE | STGM_SHARE_EXCLUSIVE, FILE_ATTRIBUTE_NORMAL,
                               FALSE, nullptr, &stream), tr(S::OpenTempPng));
    ComPtr<IWICBitmapEncoder> encoder;
    checkWic(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder), tr(S::CreatePng));
    checkWic(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache), tr(S::InitializePng));
    ComPtr<IWICBitmapFrameEncode> frame;
    checkWic(encoder->CreateNewFrame(&frame, nullptr), tr(S::CreatePngFrame));
    checkWic(frame->Initialize(nullptr), tr(S::InitializePngFrame));
    UINT width{}, height{};
    checkWic(source->GetSize(&width, &height), tr(S::PngSize));
    checkWic(frame->SetSize(width, height), tr(S::PngFrameSize));
    WICPixelFormatGUID format{};
    checkWic(source->GetPixelFormat(&format), tr(S::OriginalPixelFormat));
    if (format != GUID_WICPixelFormat64bppRGBA && format != GUID_WICPixelFormat48bppRGB &&
        format != GUID_WICPixelFormat16bppGray) format = GUID_WICPixelFormat32bppBGRA;
    checkWic(frame->SetPixelFormat(&format), tr(S::PngPixels));
    checkWic(frame->WriteSource(source, nullptr), tr(S::EncodePng));
    checkWic(frame->Commit(), tr(S::CommitPngFrame));
    checkWic(encoder->Commit(), tr(S::CommitPng));
    frame.Reset();
    encoder.Reset();
    checkWic(stream->Commit(STGC_DEFAULT), tr(S::WritePng));
}
}
