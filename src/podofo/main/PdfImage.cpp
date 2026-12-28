// SPDX-FileCopyrightText: 2005 Dominik Seichter <domseichter@web.de>
// SPDX-FileCopyrightText: 2020 Francesco Pretto <ceztko@gmail.com>
// SPDX-License-Identifier: LGPL-2.0-or-later OR MPL-2.0

#include <podofo/private/PdfDeclarationsPrivate.h>
#include "PdfImage.h"

#include <csetjmp>

#ifdef __MINGW32__
// Workaround <csetjmp> including <Windows.h> in MINGW
// See https://github.com/podofo/podofo/commit/939ec73578e09aab11012bd38a034a74da1a202c#commitcomment-141054513
#include <podofo/private/WindowsLeanMean.h>
#endif // __MINGW32__

#ifdef PODOFO_HAVE_TIFF_LIB
#ifdef USE_WIN32_FILEIO
// Workaround possible definition of USE_WIN32_FILEIO, which
// will cause inclusion of Windows.h, ending in clashes.
// It's not really needed, so just undef it
// See https://github.com/podofo/podofo/issues/152
#undef USE_WIN32_FILEIO
#endif // USE_WIN32_FILEIO
extern "C" {
#include <tiffio.h>
}
#endif // PODOFO_HAVE_TIFF_LIB

#include <utf8cpp/utf8.h>

#include <podofo/private/FileSystem.h>
#include <podofo/private/ImageUtils.h>
#include <podofo/private/PdfDrawingOperations.h>

#include <pdfium/core/fxcodec/fax/faxmodule.h>

#include "PdfDocument.h"
#include "PdfDictionary.h"
#include "PdfArray.h"
#include "PdfColor.h"
#include "PdfObjectStream.h"
#include <podofo/auxiliary/StreamDevice.h>

// TIFF and JPEG headers already included through "PdfFiltersPrivate.h",
// although in opposite order (first JPEG, then TIFF), if available of course

using namespace std;
using namespace PoDoFo;

#ifdef PODOFO_HAVE_PNG_LIB
#include <png.h>
static void createPngContext(png_structp& png, png_infop& pnginfo);
#endif // PODOFO_HAVE_PNG_LIB

static void fetchPDFScanLineRGB(unsigned char* dstScanLine,
    unsigned width, const unsigned char* srcScanLine, PdfPixelFormat srcPixelFormat);
static void invalidateImageInfo(PdfImageInfo& info);
static void checkImageDimensions(unsigned width, unsigned height);

PdfImage::PdfImage(PdfDocument& doc)
    : PdfXObject(doc, PdfXObjectType::Image), m_ColorSpace(PdfColorSpaceFilterFactory::GetUnkownInstancePtr()), m_Width(0), m_Height(0), m_BitsPerComponent(0)
{
}

void PdfImage::DecodeTo(charbuff& buffer, PdfPixelFormat format, int scanLineSize) const
{
    buffer.resize(getBufferSize(format));
    SpanStreamDevice stream(buffer);
    DecodeTo(stream, format, scanLineSize);
}

void PdfImage::DecodeTo(const bufferspan& buffer, PdfPixelFormat format, int scanLineSize) const
{
    SpanStreamDevice stream(buffer);
    DecodeTo(stream, format, scanLineSize);
}

// TODO: Improve performance and format support
void PdfImage::DecodeTo(OutputStream& stream, PdfPixelFormat format, int scanLineSize) const
{
    auto istream = GetObject().MustGetStream().GetInputStream();
    auto& mediaFilters = istream.GetMediaFilters();
    charbuff imageData;
    ContainerStreamDevice device(imageData);
    istream.CopyTo(device);

    // TODO: Consider premultiplying alpha for buffer formats
    //  that don't have an alpha chnanel. Consider also opt-out flag
    charbuff smaskData;
    switch (format)
    {
        case PdfPixelFormat::RGBA:
        case PdfPixelFormat::BGRA:
        case PdfPixelFormat::ARGB:
        case PdfPixelFormat::ABGR:
        {
            auto smaskObj = GetDictionary().FindKey("SMask");
            if (smaskObj != nullptr)
            {
                unique_ptr<const PdfImage> smask;
                if (!PdfXObject::TryCreateFromObject(*smaskObj, smask) ||
                    (smask->GetObject().MustGetStream().CopyTo(smaskData), smaskData.size() < (size_t)m_Width * m_Height))
                {
                    PoDoFo::LogMessage(PdfLogSeverity::Warning, "Invalid /SMask");
                    smaskData.clear();
                }
            }
            break;
        }
        default:
            break;
    }

    if (mediaFilters.size() == 0)
    {
        // 64-bit, as the product exceeds a 32-bit size_t within the 16-bit /Width and /Height
        if ((uint64_t)m_ColorSpace->GetSourceScanLineSize(m_Width, m_BitsPerComponent) * m_Height > imageData.size())
            PODOFO_RAISE_ERROR_INFO(PdfErrorCode::UnsupportedImageFormat, "The source buffer size is too small");

        utls::FetchImage(stream, format, scanLineSize, (const unsigned char*)imageData.data(),
            m_Width, m_Height, m_BitsPerComponent, *m_ColorSpace, smaskData);
    }
    else
    {
        switch (mediaFilters[0])
        {
            case PdfFilterType::DCTDecode:
            {
#ifdef PODOFO_HAVE_JPEG_LIB
                jpeg_decompress_struct ctx;

                JpegErrorHandler jerr;
                try
                {
                    InitJpegDecompressContext(ctx, jerr);

                    PoDoFo::jpeg_memory_src(&ctx, reinterpret_cast<JOCTET*>(imageData.data()), imageData.size());

                    if (jpeg_read_header(&ctx, TRUE) <= 0)
                        PODOFO_RAISE_ERROR(PdfErrorCode::UnexpectedEOF);

                    if (ctx.out_color_space != JCS_CMYK)
                    {
                        // out_color_space must be set after jpeg_read_header() and before jpeg_start_decompress()
                        ctx.out_color_space = format == PdfPixelFormat::Grayscale ? JCS_GRAYSCALE : JCS_RGB;
                    }

                    jpeg_start_decompress(&ctx);

                    // The destination scan line is sized from the dictionary /Width
                    // and /Height, but the decode loop is driven by the JPEG dimensions:
                    // refuse a mismatch instead of writing past the scan line
                    if (ctx.output_width != m_Width || ctx.output_height != m_Height)
                    {
                        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::UnsupportedImageFormat,
                            "The JPEG dimensions {}x{} don't match the image /Width {} and /Height {}",
                            ctx.output_width, ctx.output_height, m_Width, m_Height);
                    }

                    utls::FetchImageJPEG(stream, format, scanLineSize, &ctx, m_Width, m_Height, smaskData);
                }
                catch (...)
                {
                    jpeg_destroy_decompress(&ctx);
                    throw;
                }

                jpeg_destroy_decompress(&ctx);
#else
                PODOFO_RAISE_ERROR_INFO(PdfErrorCode::NotImplemented, "Missing jpeg support");
#endif
                break;
            }
            case PdfFilterType::CCITTFaxDecode:
            {
                int k = 0;
                bool endOfLine = false;
                bool encodedByteAlign = false;
                bool blackIs1 = false;
                int columns = 1728;
                int rows = 0;
                auto decodeParms = istream.GetMediaDecodeParms()[0];
                if (decodeParms != nullptr)
                {
                    k = (int)decodeParms->FindKeyAsSafe<int64_t>("K");
                    endOfLine = decodeParms->FindKeyAsSafe<bool>("EndOfLine");
                    encodedByteAlign = decodeParms->FindKeyAsSafe<bool>("EncodedByteAlign");
                    blackIs1 = decodeParms->FindKeyAsSafe<bool>("BlackIs1");
                    columns = (int)decodeParms->FindKeyAsSafe<int64_t>("Columns", 1728);
                    rows = (int)decodeParms->FindKeyAsSafe<int64_t>("Rows");
                }
                // The fax decoder counts the source bits in an int and traps
                // on a larger payload: reject it with an error instead
                if (imageData.size() > (size_t)std::numeric_limits<int>::max() / 8)
                {
                    PODOFO_RAISE_ERROR_INFO(PdfErrorCode::UnsupportedImageFormat,
                        "The CCITT payload of {} bytes is too big to be decoded", imageData.size());
                }

                auto decoder = chromium::FaxModule::CreateDecoder(
                    pdfium::span<const uint8_t>((const uint8_t *)imageData.data(), imageData.size()),
                    (int)m_Width, (int)m_Height, k, endOfLine, encodedByteAlign, blackIs1, columns, rows);
                if (decoder == nullptr)
                {
                    PODOFO_RAISE_ERROR_INFO(PdfErrorCode::UnsupportedImageFormat,
                        "Invalid CCITT decode parameters: /Columns {}, /Rows {}, /Width {}, /Height {}",
                        columns, rows, m_Width, m_Height);
                }

                utls::FetchImageCCITT(stream, format, scanLineSize, *decoder, m_Width, m_Height, blackIs1, smaskData);
                break;
            }
            case PdfFilterType::JBIG2Decode:
            case PdfFilterType::JPXDecode:
            default:
                PODOFO_RAISE_ERROR(PdfErrorCode::UnsupportedFilter);
        }
    }
}

charbuff PdfImage::GetDecodedCopy(PdfPixelFormat format)
{
    charbuff buffer;
    DecodeTo(buffer, format);
    return buffer;
}

bool PdfImage::TryFetchRawImageInfo(PdfImageInfo& info)
{
    invalidateImageInfo(info);
    auto stream = GetObject().GetStream();
    if (stream == nullptr)
        return false;

    auto input = stream->GetInputStream();
    info.Filters = input.GetMediaFilters();

    if (info.Filters->size() == 0)
    {
    Unwrapped:
        // All the info is available in the PDF object
        info.Width = m_Width;
        info.Height = m_Height;
        info.BitsPerComponent = m_BitsPerComponent;
        info.ColorSpace = PdfColorSpaceInitializer(shared_ptr(m_ColorSpace));
        return true;
    }
    else
    {
        switch ((*info.Filters)[0])
        {
            case PdfFilterType::DCTDecode:
            {
                charbuff imageData;
                ContainerStreamDevice device(imageData);
                input.CopyTo(device);

#ifdef PODOFO_HAVE_JPEG_LIB
                jpeg_decompress_struct ctx;

                JpegErrorHandler jerr;
                try
                {
                    InitJpegDecompressContext(ctx, jerr);

                    PoDoFo::jpeg_memory_src(&ctx, reinterpret_cast<JOCTET*>(imageData.data()), imageData.size());

                    if (jpeg_read_header(&ctx, TRUE) <= 0)
                        return false;

                    info.Width = ctx.image_width;
                    info.Height = ctx.image_height;
                    info.BitsPerComponent = 8; // CHECK-ME
                    switch (ctx.out_color_space)
                    {
                        case JCS_CMYK:
                            info.ColorSpace = PdfColorSpaceFilterFactory::GetDeviceCMYKInstancePtr();
                            break;
#if !defined(LIBJPEG_TURBO_VERSION)
                        // CHECK-ME: I think It should imply /DeviceRGB as during
                        // the decode the destination pixel format is enforced
                        case JCS_BG_RGB: // Only defined in older libjpeg
#endif
                        case JCS_RGB:
                            info.ColorSpace = PdfColorSpaceFilterFactory::GetDeviceRGBInstancePtr();
                            break;
                        case JCS_GRAYSCALE:
                            info.ColorSpace = PdfColorSpaceFilterFactory::GetDeviceGrayInstancePtr();
                            break;
                        default:
                            // Do nothing, it's null by default
                            break;
                    }
                }
                catch (...)
                {
                    jpeg_destroy_decompress(&ctx);
                    throw;
                }

                jpeg_destroy_decompress(&ctx);
#else
                PODOFO_RAISE_ERROR_INFO(PdfErrorCode::NotImplemented, "Missing jpeg support");
#endif
                return true;
            }
            case PdfFilterType::CCITTFaxDecode:
            {
                // Tiff like images are unwrapped, so all the info is
                // available in the PDF object
                goto Unwrapped;
            }
            case PdfFilterType::JBIG2Decode:
            case PdfFilterType::JPXDecode:
            default:
                return false;
        }
    }
}

PdfXObjectForm* PdfImage::getForm() const
{
    return m_Transformation.get();
}

PdfImage::PdfImage(PdfObject& obj)
    : PdfXObject(obj, PdfXObjectType::Image), m_ColorSpace(PdfColorSpaceFilterFactory::GetUnkownInstancePtr())
{
    auto& dict = this->GetDictionary();
    m_Width = static_cast<unsigned short>(dict.FindKeyAsSafe<int64_t>("Width"));
    m_Height = static_cast<unsigned short>(dict.FindKeyAsSafe<int64_t>("Height"));
    m_BitsPerComponent = static_cast<unsigned char>(dict.FindKeyAsSafe<int64_t>("BitsPerComponent"));

    auto csObj = dict.FindKey("ColorSpace");
    if (csObj == nullptr)
    {
        bool isImageMask;
        if (dict.TryFindKeyAs("ImageMask"_n, isImageMask) && isImageMask)
        {
            // ISO 32000-2:2020 8.9.6.2 Stencil masking: "An image mask (an
            // image XObject whose ImageMask entry is true) is a monochrome
            // image in which each sample is specified by a single bit"
            m_ColorSpace = PdfColorSpaceFilterFactory::GetDeviceGrayInstancePtr();
        }
    }
    else
    {
        if (!PdfColorSpaceFilterFactory::TryCreateFromObject(*csObj, m_ColorSpace))
            m_ColorSpace = PdfColorSpaceFilterFactory::GetUnkownInstancePtr();
    }
}

void PdfImage::SetSoftMask(const PdfImage& softmask)
{
    GetDictionary().AddKeyIndirect("SMask"_n, softmask.GetObject());
}

void PdfImage::SetData(const bufferview& buffer, unsigned width, unsigned height, PdfPixelFormat format, int scanLineSize)
{
    SpanStreamDevice stream(buffer);
    SetData(stream, width, height, format, scanLineSize);
}

void PdfImage::SetData(InputStream& stream, unsigned width, unsigned height, PdfPixelFormat format, int scanLineSize)
{
    checkImageDimensions(width, height);

    PdfColorSpaceType colorSpace;
    unsigned defaultScanLineSize;
    unsigned pdfScanLineSize;
    bool needFetch = false;
    switch (format)
    {
        case PdfPixelFormat::Grayscale:
            colorSpace = PdfColorSpaceType::DeviceGray;
            defaultScanLineSize = 4 * ((width + 3) / 4);
            pdfScanLineSize = width;
            break;
        case PdfPixelFormat::RGB24:
            colorSpace = PdfColorSpaceType::DeviceRGB;
            defaultScanLineSize = 4 * ((3 * width + 3) / 4);
            pdfScanLineSize = 3 * width;
            break;
        case PdfPixelFormat::BGR24:
            colorSpace = PdfColorSpaceType::DeviceRGB;
            defaultScanLineSize = 4 * ((3 * width + 3) / 4);
            pdfScanLineSize = 3 * width;
            needFetch = true;
            break;
        case PdfPixelFormat::RGBA:
        case PdfPixelFormat::BGRA:
        case PdfPixelFormat::ARGB:
        case PdfPixelFormat::ABGR:
            PODOFO_RAISE_ERROR_INFO(PdfErrorCode::NotImplemented, "Missing transparency support");
        default:
            PODOFO_RAISE_ERROR(PdfErrorCode::InvalidEnumValue);
    }

    if (scanLineSize >= 0 && (unsigned)scanLineSize < pdfScanLineSize)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::ValueOutOfRange, "The scan line size is too small for the image width");

    auto output = GetObject().GetOrCreateStream().GetOutputStream();
    charbuff lineBuffer(scanLineSize < 0 ? defaultScanLineSize : (unsigned)scanLineSize);
    if (needFetch)
    {
        // The format is not compatible with PDF layout
        charbuff pdfLineBuffer(pdfScanLineSize);
        for (unsigned i = 0; i < height; i++)
        {
            stream.Read(lineBuffer.data(), lineBuffer.size());
            fetchPDFScanLineRGB((unsigned char*)pdfLineBuffer.data(), width, (const unsigned char*)lineBuffer.data(), format);
            output.Write(pdfLineBuffer.data(), pdfScanLineSize);
        }
    }
    else
    {
        for (unsigned i = 0; i < height; i++)
        {
            stream.Read(lineBuffer.data(), lineBuffer.size());
            output.Write(lineBuffer.data(), pdfScanLineSize);
        }
    }

    m_ColorSpace = PdfColorSpaceFilterFactory::GetTrivialFilterPtr(colorSpace);
    m_Width = width;
    m_Height = height;
    m_BitsPerComponent = 8;
    m_Transformation = nullptr;

    auto& dict = GetDictionary();
    dict.AddKey("Width"_n, static_cast<int64_t>(width));
    dict.AddKey("Height"_n, static_cast<int64_t>(height));
    dict.AddKey("BitsPerComponent"_n, static_cast<int64_t>(8));
    dict.AddKey("ColorSpace"_n, PdfName(PoDoFo::ToString(colorSpace)));
    // Remove possibly existing /Decode array
    dict.RemoveKey("Decode");
}

void PdfImage::SetDataRaw(const bufferview& buffer, const PdfImageInfo& info)
{
    SpanStreamDevice stream(buffer);
    SetDataRaw(stream, info);
}

void PdfImage::SetDataRaw(InputStream& stream, const PdfImageInfo& info)
{
    setDataRaw(stream, info, PdfImageLoadFlags::None);
}

void PdfImage::setDataRaw(InputStream& stream, const PdfImageInfo& info, PdfImageLoadFlags flags)
{
    if (info.ColorSpace.IsNull())
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidHandle, "Missing color space");

    checkImageDimensions(info.Width, info.Height);
    m_ColorSpace = info.ColorSpace.GetFilterPtr();
    m_Width = info.Width;
    m_Height = info.Height;
    m_BitsPerComponent = info.BitsPerComponent;
    if ((flags & PdfImageLoadFlags::SkipTransform) == PdfImageLoadFlags::None)
        m_Transformation = getTransformation(info.Orientation);

    auto& dict = GetDictionary();
    dict.AddKey("Width"_n, static_cast<int64_t>(info.Width));
    dict.AddKey("Height"_n, static_cast<int64_t>(info.Height));
    dict.AddKey("BitsPerComponent"_n, static_cast<int64_t>(info.BitsPerComponent));
    if (info.DecodeArray.size() == 0)
    {
        dict.RemoveKey("Decode");
    }
    else
    {
        PdfArray decodeArr;
        for (unsigned i = 0; i < info.DecodeArray.size(); i++)
            decodeArr.Add(PdfObject(info.DecodeArray[i]));

        dict.AddKey("Decode"_n, decodeArr);
    }

    dict.AddKey("ColorSpace"_n, info.ColorSpace.GetExportObject(GetDocument().GetObjects()));

    if (info.Filters.has_value())
        GetObject().GetOrCreateStream().SetData(stream, *info.Filters, true);
    else
        GetObject().GetOrCreateStream().SetData(stream);
}

PdfImageInfo PdfImage::Load(const string_view& filepath, const PdfImageLoadParams& params)
{
    // TODO: This should not look at the extension
    auto extension = fs::u8path(filepath).extension().u8string();
    extension = utls::ToLower(extension);

    PdfImageInfo info;
    charbuff buffer;
    unique_ptr<InputStream> stream;
    if (extension.length() == 0)
        goto Fail;

#ifdef PODOFO_HAVE_TIFF_LIB
    if (extension == ".tif" || extension == ".tiff")
    {
        loadFromTiff(filepath, params, buffer, info);
        stream.reset(new SpanStreamDevice(buffer));
        goto Success;
    }
#endif

#ifdef PODOFO_HAVE_JPEG_LIB
    if (extension == ".jpg" || extension == ".jpeg")
    {
        loadFromJpeg(filepath, info);
        stream.reset(new FileStreamDevice(filepath));
        goto Success;
    }
#endif

#ifdef PODOFO_HAVE_PNG_LIB
    if (extension == ".png")
    {
        loadFromPng(filepath, buffer, info);
        stream.reset(new SpanStreamDevice(buffer));
        goto Success;
    }
#endif

Fail:
    PODOFO_RAISE_ERROR_INFO(PdfErrorCode::UnsupportedImageFormat, filepath);

Success:
    setDataRaw(*stream, info, params.Flags);
    return info;
}

PdfImageInfo PdfImage::LoadFromBuffer(const bufferview& buffer, const PdfImageLoadParams& params)
{
    if (buffer.size() < 4)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::UnsupportedImageFormat, "Buffer too small for magic number");

    PdfImageInfo info;
    charbuff dstbuff;
    unique_ptr<InputStream> stream;

#ifdef PODOFO_HAVE_TIFF_LIB
    if ((buffer[0] == '\x49' && buffer[1] == '\x49' && buffer[2] == '\x2A' && buffer[3] == '\x00') ||
        (buffer[0] == '\x4D' && buffer[1] == '\x4D' && buffer[2] == '\x00' && buffer[3] == '\x2A'))
    {
        loadFromTiffData((const unsigned char*)buffer.data(), buffer.size(), params, dstbuff, info);
        stream.reset(new SpanStreamDevice(dstbuff));
        goto Success;
    }
#endif

#ifdef PODOFO_HAVE_JPEG_LIB
    if (buffer[0] == '\xFF' && buffer[1] == '\xD8' && buffer[2] == '\xFF')
    {
        loadFromJpegData((const unsigned char*)buffer.data(), buffer.size(), info);
        stream.reset(new SpanStreamDevice(buffer));
        goto Success;
    }
#endif

#ifdef PODOFO_HAVE_PNG_LIB
    if (buffer[0] == '\x89' && buffer[1] == '\x50' && buffer[2] == '\x4E' && buffer[3] == '\x47')
    {
        loadFromPngData((const unsigned char*)buffer.data(), buffer.size(), dstbuff, info);
        stream.reset(new SpanStreamDevice(dstbuff));
        goto Success;
    }
#endif

    PODOFO_RAISE_ERROR_INFO(PdfErrorCode::UnsupportedImageFormat, "Unknown magic number");

Success:
    setDataRaw(*stream, info, params.Flags);
    return info;
}

void PdfImage::ExportTo(charbuff& buff, PdfExportFormat format, PdfArray args) const
{
    buff.clear();
    switch (format)
    {
        case PdfExportFormat::Png:
            PODOFO_RAISE_ERROR(PdfErrorCode::NotImplemented);
        case PdfExportFormat::Jpeg:
#ifdef PODOFO_HAVE_JPEG_LIB
            exportToJpeg(buff, args);
#else
            PODOFO_RAISE_ERROR_INFO(PdfErrorCode::NotImplemented, "Missing jpeg support");
#endif
            break;
        default:
            PODOFO_RAISE_ERROR(PdfErrorCode::InvalidEnumValue);
    }
}

#ifdef PODOFO_HAVE_JPEG_LIB

void PdfImage::loadFromJpeg(const string_view& filepath, PdfImageInfo& info)
{
    FILE* file = utls::fopen(filepath, "rb");
    if (file == nullptr)
    {
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::FileNotFound,
            "{} not found or error opening file", filepath);
    }

    jpeg_decompress_struct ctx;
    JpegErrorHandler jerr;
    try
    {
        InitJpegDecompressContext(ctx, jerr);
        jpeg_stdio_src(&ctx, file);

        loadFromJpegInfo(ctx, info);
    }
    catch (...)
    {
        jpeg_destroy_decompress(&ctx);
        fclose(file);
        throw;
    }

    jpeg_destroy_decompress(&ctx);
    fclose(file);
}

void PdfImage::exportToJpeg(charbuff& destBuff, const PdfArray& args) const
{
    int jquality = 85;
    double quality;
    if (args.GetSize() >= 1 && args[0].TryGetReal(quality))
    {
        // Assume first argument is jpeg quality in range [0, 1]
        jquality = (int)(std::clamp(quality, 0.0, 1.0) * 100);
    }

    charbuff inputBuff;
    DecodeTo(inputBuff, PdfPixelFormat::RGB24);

    jpeg_compress_struct ctx;
    JpegErrorHandler jerr;

    try
    {
        InitJpegCompressContext(ctx, jerr);

        JpegBufferDestination jdest;
        PoDoFo::SetJpegBufferDestination(ctx, destBuff, jdest);

        ctx.image_width = m_Width;
        ctx.image_height = m_Height;
        ctx.input_components = 3;
        ctx.in_color_space = JCS_RGB;

        jpeg_set_defaults(&ctx);

        jpeg_set_quality(&ctx, jquality, TRUE);
        jpeg_start_compress(&ctx, TRUE);

        unsigned scanLineSize = 4 * ((m_Width * 3 + 3) / 4);
        JSAMPROW row_pointer[1];
        for (unsigned i = 0; i < m_Height; i++)
        {
            row_pointer[0] = (unsigned char*)(inputBuff.data() + i * scanLineSize);
            (void)jpeg_write_scanlines(&ctx, row_pointer, 1);
        }

        jpeg_finish_compress(&ctx);
    }
    catch (...)
    {
        jpeg_destroy_compress(&ctx);
        throw;
    }

    jpeg_destroy_compress(&ctx);
}

void PdfImage::loadFromJpegData(const unsigned char* data, size_t len, PdfImageInfo& info)
{
    jpeg_decompress_struct ctx;
    JpegErrorHandler jerr;

    try
    {
        InitJpegDecompressContext(ctx, jerr);
        jpeg_memory_src(&ctx, data, len);

        loadFromJpegInfo(ctx, info);
    }
    catch (...)
    {
        jpeg_destroy_decompress(&ctx);
        throw;
    }
    jpeg_destroy_decompress(&ctx);
}

void PdfImage::loadFromJpegInfo(jpeg_decompress_struct& ctx, PdfImageInfo& info)
{
    if (jpeg_read_header(&ctx, TRUE) <= 0)
    {
        jpeg_destroy_decompress(&ctx);
        PODOFO_RAISE_ERROR(PdfErrorCode::UnexpectedEOF);
    }

    jpeg_start_decompress(&ctx);

    info.Width = ctx.output_width;
    info.Height = ctx.output_height;
    info.BitsPerComponent = 8;
    info.Filters = { PdfFilterType::DCTDecode };

    // I am not sure whether this switch is fully correct.
    // it should handle all cases though.
    // Index jpeg files might look strange as jpeglib+
    // returns 1 for them.
    switch (ctx.output_components)
    {
        case 3:
        {
            info.ColorSpace = PdfColorSpaceFilterFactory::GetDeviceRGBInstancePtr();
            break;
        }
        case 4:
        {
            info.ColorSpace = PdfColorSpaceFilterFactory::GetDeviceCMYKInstancePtr();

            // The jpeg-doc isn't specific on this point, but cmyk's seem to be stored
            // in an inverted fashion. Fix by attaching a decode array
            info.DecodeArray.push_back(1.0);
            info.DecodeArray.push_back(0.0);
            info.DecodeArray.push_back(1.0);
            info.DecodeArray.push_back(0.0);
            info.DecodeArray.push_back(1.0);
            info.DecodeArray.push_back(0.0);
            info.DecodeArray.push_back(1.0);
            info.DecodeArray.push_back(0.0);
            break;
        }
        default:
        {
            info.ColorSpace = PdfColorSpaceFilterFactory::GetDeviceGrayInstancePtr();
            break;
        }
    }
}

#endif // PODOFO_HAVE_JPEG_LIB

#ifdef PODOFO_HAVE_TIFF_LIB

static void TIFFErrorWarningHandler(const char*, const char*, va_list)
{
    // Do nothing
}

void PdfImage::loadFromTiffHandle(void* handle, const PdfImageLoadParams& params, charbuff& buffer, PdfImageInfo& info)
{
    TIFF* hInTiffHandle = (TIFF*)handle;

    uint32_t row, width, height;
    uint16_t samplesPerPixel, bitsPerSample;
    uint16_t* sampleInfo;
    uint16_t extraSamples;
    uint16_t planarConfig, photoMetric, orientation;
    int32_t resolutionUnit;

    // Set the page/image index in the tiff context
    TIFFSetDirectory(hInTiffHandle, (uint16_t)params.ImageIndex);

    TIFFGetField(hInTiffHandle, TIFFTAG_IMAGEWIDTH, &width);
    TIFFGetField(hInTiffHandle, TIFFTAG_IMAGELENGTH, &height);
    TIFFGetFieldDefaulted(hInTiffHandle, TIFFTAG_BITSPERSAMPLE, &bitsPerSample);
    TIFFGetFieldDefaulted(hInTiffHandle, TIFFTAG_SAMPLESPERPIXEL, &samplesPerPixel);
    TIFFGetFieldDefaulted(hInTiffHandle, TIFFTAG_PLANARCONFIG, &planarConfig);
    TIFFGetFieldDefaulted(hInTiffHandle, TIFFTAG_PHOTOMETRIC, &photoMetric);
    TIFFGetFieldDefaulted(hInTiffHandle, TIFFTAG_EXTRASAMPLES, &extraSamples, &sampleInfo);
    TIFFGetFieldDefaulted(hInTiffHandle, TIFFTAG_ORIENTATION, &orientation);

    resolutionUnit = 0;
    float resX;
    float resY;
    TIFFGetFieldDefaulted(hInTiffHandle, TIFFTAG_XRESOLUTION, &resX);
    TIFFGetFieldDefaulted(hInTiffHandle, TIFFTAG_YRESOLUTION, &resY);
    TIFFGetFieldDefaulted(hInTiffHandle, TIFFTAG_RESOLUTIONUNIT, &resolutionUnit);

    int colorChannels = samplesPerPixel - extraSamples;

    int bitsPixel = bitsPerSample * samplesPerPixel;

    // TODO: implement special cases
    if (TIFFIsTiled(hInTiffHandle))
        PODOFO_RAISE_ERROR(PdfErrorCode::UnsupportedImageFormat);

    if (planarConfig != PLANARCONFIG_CONTIG && colorChannels != 1)
        PODOFO_RAISE_ERROR(PdfErrorCode::UnsupportedImageFormat);

    // Checked early, as the scan lines are read before setting the data
    checkImageDimensions(width, height);

    info.Width = width;
    info.Height = height;
    info.BitsPerComponent = (unsigned char)bitsPerSample;
    info.Orientation = (PdfImageOrientation)orientation;
    switch (photoMetric)
    {
        case PHOTOMETRIC_MINISBLACK:
        {
            if (bitsPixel == 1)
            {
                info.DecodeArray.push_back(0);
                info.DecodeArray.push_back(1);
                info.ColorSpace = PdfColorSpaceFilterFactory::GetDeviceGrayInstancePtr();
            }
            else if (bitsPixel == 8 || bitsPixel == 16)
            {
                info.ColorSpace = PdfColorSpaceFilterFactory::GetDeviceGrayInstancePtr();
            }
            else
            {
                PODOFO_RAISE_ERROR(PdfErrorCode::UnsupportedImageFormat);
            }
            break;
        }
        case PHOTOMETRIC_MINISWHITE:
        {
            if (samplesPerPixel == 1)
            {
                if (bitsPixel == 1)
                {
                    info.DecodeArray.push_back(1);
                    info.DecodeArray.push_back(0);
                    info.ColorSpace = PdfColorSpaceFilterFactory::GetDeviceGrayInstancePtr();
                }
                else if (bitsPixel == 8 || bitsPixel == 16)
                {
                    info.ColorSpace = PdfColorSpaceFilterFactory::GetDeviceGrayInstancePtr();
                }
                else
                {
                    PODOFO_RAISE_ERROR(PdfErrorCode::UnsupportedImageFormat);
                }
            }
            else if (samplesPerPixel == 3 && bitsPerSample == 8)
            {
                // NOTE: PHOTOMETRIC_MINISWHITE should be used only for B&W images,
                // but TestRotations.tif uses samplesPerPixel == 3 and bitsPixel == 8
                // to identify a RGB image. Some viewer/editors adhere to this
                // convention, eg. Windows Photo Viewer. Some others, like Gimp,
                // don't
                info.ColorSpace = PdfColorSpaceFilterFactory::GetDeviceRGBInstancePtr();
            }
            else
            {
                PODOFO_RAISE_ERROR(PdfErrorCode::UnsupportedImageFormat);
            }

            break;
        }
        case PHOTOMETRIC_RGB:
        {
            if (bitsPixel != 24)
                PODOFO_RAISE_ERROR(PdfErrorCode::UnsupportedImageFormat);

            info.ColorSpace = PdfColorSpaceFilterFactory::GetDeviceRGBInstancePtr();
            break;
        }
        case PHOTOMETRIC_SEPARATED:
        {
            if (bitsPixel != 32)
                PODOFO_RAISE_ERROR(PdfErrorCode::UnsupportedImageFormat);

            info.ColorSpace = PdfColorSpaceFilterFactory::GetDeviceCMYKInstancePtr();
            break;
        }
        case PHOTOMETRIC_PALETTE:
        {
            // In this case, the colormap becomes the lookup table of
            // an /Indexed color space, whose pixels are single indices
            // of at most 8 bits
            if (samplesPerPixel != 1 || bitsPerSample > 8)
            {
                PODOFO_RAISE_ERROR_INFO(PdfErrorCode::UnsupportedImageFormat,
                    "Unsupported palette TIFF with {} samples per pixel and {} bits per sample",
                    samplesPerPixel, bitsPerSample);
            }

            unsigned numColors = (1 << bitsPixel);
            info.DecodeArray.push_back(0);
            info.DecodeArray.push_back(numColors - 1);

            uint16_t* rgbRed;
            uint16_t* rgbGreen;
            uint16_t* rgbBlue;
            if (TIFFGetField(hInTiffHandle, TIFFTAG_COLORMAP, &rgbRed, &rgbGreen, &rgbBlue) == 0)
                PODOFO_RAISE_ERROR_INFO(PdfErrorCode::UnsupportedImageFormat, "Missing TIFF colormap");

            charbuff data(numColors * 3);

            for (unsigned clr = 0; clr < numColors; clr++)
            {
                data[3 * clr + 0] = (char)(rgbRed[clr] / 257);
                data[3 * clr + 1] = (char)(rgbGreen[clr] / 257);
                data[3 * clr + 2] = (char)(rgbBlue[clr] / 257);
            }

            // Create a colorspace object
            auto& idxObj = this->GetDocument().GetObjects().CreateDictionaryObject();
            idxObj.GetOrCreateStream().SetData(data);

            // Add the colorspace to our image
            info.ColorSpace = PdfColorSpaceInitializer(std::make_shared<PdfColorSpaceFilterIndexed>(
                PdfColorSpaceInitializer(PdfColorSpaceFilterFactory::GetDeviceRGBInstancePtr()), numColors, std::move(data)));
            break;
        }

        default:
        {
            PODOFO_RAISE_ERROR(PdfErrorCode::UnsupportedImageFormat);
            break;
        }
    }

    // NOTE: The buffer grows with the rows actually read, as compression
    // and shared strips leave the declared size unbounded by the input size
    size_t scanlineSize = TIFFScanlineSize(hInTiffHandle);
    buffer.clear();
    for (row = 0; row < height; row++)
    {
        size_t offset = buffer.size();
        buffer.resize(offset + scanlineSize);
        if (TIFFReadScanline(hInTiffHandle, &buffer[offset], row) == (-1))
            PODOFO_RAISE_ERROR(PdfErrorCode::UnsupportedImageFormat);
    }
}

void PdfImage::loadFromTiff(const string_view& filename, const PdfImageLoadParams& params, charbuff& buffer, PdfImageInfo& info)
{
    TIFFSetErrorHandler(TIFFErrorWarningHandler);
    TIFFSetWarningHandler(TIFFErrorWarningHandler);

    if (filename.length() == 0)
        PODOFO_RAISE_ERROR(PdfErrorCode::InvalidHandle);

#ifdef _WIN32
    auto filename16 = utf8::utf8to16((string)filename);
    TIFF* handle = TIFFOpenW((wchar_t*)filename16.c_str(), "rb");
#else
    // NOTE: The view may not be NUL terminated
    TIFF* handle = TIFFOpen(string(filename).c_str(), "rb");
#endif

    if (handle == nullptr)
    {
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::FileNotFound,
            "{} not found or error opening file", filename);
    }

    try
    {
        loadFromTiffHandle(handle, params, buffer, info);
    }
    catch (...)
    {
        TIFFClose(handle);
        throw;
    }

    TIFFClose(handle);
}

struct TiffMemoryBuffer
{
    const unsigned char* Data;
    size_t Size;
    toff_t Offset;
};

static tsize_t tiffReadProc(thandle_t handle, tdata_t buf, tsize_t size)
{
    TiffMemoryBuffer* buffer = (TiffMemoryBuffer*)handle;
    tsize_t readBytes = std::min(size, (tsize_t)(buffer->Size - buffer->Offset));
    if (readBytes > 0)
    {
        memcpy(buf, buffer->Data + buffer->Offset, readBytes);
        buffer->Offset += readBytes;
    }
    return readBytes;
}

static tsize_t tiffWriteProc(thandle_t, tdata_t, tsize_t)
{
    return 0;
}

static toff_t tiffSeekProc(thandle_t handle, toff_t off, int whence)
{
    TiffMemoryBuffer* buffer = (TiffMemoryBuffer*)handle;
    toff_t nextOffset;
    switch (whence)
    {
        case SEEK_SET:
            nextOffset = off;
            break;
        case SEEK_CUR:
            nextOffset = buffer->Offset + off;
            break;
        case SEEK_END:
            nextOffset = buffer->Size + off;
            break;
        default:
            return (toff_t)-1;
    }

    if (nextOffset > buffer->Size)
        return (toff_t)-1;

    buffer->Offset = nextOffset;
    return buffer->Offset;
}

static int tiffCloseProc(thandle_t)
{
    return 0;
}

static toff_t tiffSizeProc(thandle_t handle)
{
    TiffMemoryBuffer* buffer = (TiffMemoryBuffer*)handle;
    return (toff_t)buffer->Size;
}

static int tiffMapProc(thandle_t, tdata_t*, toff_t*)
{
    return 0;
}

static void tiffUnmapProc(thandle_t, tdata_t, toff_t)
{
}

void PdfImage::loadFromTiffData(const unsigned char* data, size_t len, const PdfImageLoadParams& params, charbuff& buffer, PdfImageInfo& info)
{
    TIFFSetErrorHandler(TIFFErrorWarningHandler);
    TIFFSetWarningHandler(TIFFErrorWarningHandler);

    TiffMemoryBuffer memBuffer{ data, len, 0 };
    auto handle = TIFFClientOpen("Memory", "r", (thandle_t)&memBuffer,
        tiffReadProc, tiffWriteProc, tiffSeekProc, tiffCloseProc, tiffSizeProc, tiffMapProc, tiffUnmapProc);

    if (handle == nullptr)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::UnsupportedImageFormat, "Could not open TIFF from memory");

    try
    {
        loadFromTiffHandle(handle, params, buffer, info);
    }
    catch (...)
    {
        TIFFClose(handle);
        throw;
    }

    TIFFClose(handle);
}
#endif // PODOFO_HAVE_TIFF_LIB

#ifdef PODOFO_HAVE_PNG_LIB

void PdfImage::loadFromPng(const string_view& filename, charbuff& buffer, PdfImageInfo& info)
{
    FILE* file = utls::fopen(filename, "rb");
    if (file == nullptr)
    {
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::FileNotFound,
            "{} not found or error opening file", filename);
    }

    try
    {
        loadFromPngHandle(file, buffer, info);
    }
    catch (...)
    {
        fclose(file);
        throw;
    }

    fclose(file);
}

// Run libpng calls with the error jump buffer set in this frame, which
// stays alive across them and holds no object needing destruction: a
// libpng error jumps back here and is reported as a PdfError
template <typename TFunc>
static void pngCall(png_structp png, const TFunc& func)
{
    if (setjmp(png_jmpbuf(png)))
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidHandle, "Error when reading the image");

    func();
}

void PdfImage::loadFromPngHandle(FILE* stream, charbuff& buffer, PdfImageInfo& info)
{
    png_byte header[8];
    if (fread(header, 1, 8, stream) != 8 ||
        png_sig_cmp(header, 0, 8))
    {
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::UnsupportedImageFormat, "The file could not be recognized as a PNG file");
    }

    png_structp png = nullptr;
    png_infop pnginfo = nullptr;
    try
    {
        createPngContext(png, pnginfo);
        png_init_io(png, stream);
        loadFromPngContent(png, pnginfo, buffer, info);
    }
    catch (...)
    {
        png_destroy_read_struct(&png, &pnginfo, (png_infopp)nullptr);
        throw;
    }

    png_destroy_read_struct(&png, &pnginfo, (png_infopp)nullptr);
}

struct PngMemoryBuffer
{
    const unsigned char* Data;
    size_t Size;
    size_t Offset;
};

static void pngReadFromMemory(png_structp png, png_bytep data, png_size_t length)
{
    auto buffer = (PngMemoryBuffer*)png_get_io_ptr(png);
    if (length > buffer->Size - buffer->Offset) // overflow-safe check
    {
        // NOTE: png_error call sets a longjmp, so no need to return after it
        png_error(png, "Attempt to read beyond end of buffer");
    }

    memcpy(data, buffer->Data + buffer->Offset, length);
    buffer->Offset += length;
}

void PdfImage::loadFromPngData(const unsigned char* data, size_t len, charbuff& buffer, PdfImageInfo& info)
{
    if (len < 8 || png_sig_cmp(data, 0, 8))
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::UnsupportedImageFormat, "The buffer could not be recognized as a PNG file");

    PngMemoryBuffer memBuffer = { data, len, 8 };
    png_structp png;
    png_infop pnginfo;
    try
    {
        createPngContext(png, pnginfo);
        png_set_read_fn(png, &memBuffer, pngReadFromMemory);
        loadFromPngContent(png, pnginfo, buffer, info);
    }
    catch (...)
    {
        png_destroy_read_struct(&png, &pnginfo, (png_infopp)nullptr);
        throw;
    }

    png_destroy_read_struct(&png, &pnginfo, (png_infopp)nullptr);
}

void PdfImage::loadFromPngContent(png_structp png, png_infop pnginfo, charbuff& buffer, PdfImageInfo& info)
{
    png_uint_32 width;
    png_uint_32 height;
    int depth;
    int color_type;
    int interlace;
    size_t rowLen;
    pngCall(png, [&]() {
        png_set_sig_bytes(png, 8);
        png_read_info(png, pnginfo);

        png_get_IHDR(png, pnginfo,
            &width, &height, &depth,
            &color_type, &interlace, NULL, NULL);

        // convert palette/gray image to rgb
        // expand gray bit depth if needed
        if (color_type == PNG_COLOR_TYPE_GRAY)
        {
#if PNG_LIBPNG_VER >= 10209
            png_set_expand_gray_1_2_4_to_8(png);
#else
            png_set_gray_1_2_4_to_8(pPng);
#endif
        }
        else if (color_type != PNG_COLOR_TYPE_PALETTE && depth < 8)
        {
            png_set_packing(png);
        }

        // transform transparency to alpha
        if (color_type != PNG_COLOR_TYPE_PALETTE && png_get_valid(png, pnginfo, PNG_INFO_tRNS))
            png_set_tRNS_to_alpha(png);

        if (depth == 16)
            png_set_strip_16(png);

        if (interlace != PNG_INTERLACE_NONE)
            png_set_interlace_handling(png);

        //png_set_filler (pPng, 0xff, PNG_FILLER_AFTER);

        // recheck header after setting EXPAND options
        png_read_update_info(png, pnginfo);
        png_get_IHDR(png, pnginfo,
            &width, &height, &depth,
            &color_type, &interlace, NULL, NULL);

        rowLen = png_get_rowbytes(png, pnginfo);
    });

    // Read the file
    size_t len = rowLen * height;
    buffer.resize(len);

    unique_ptr<png_bytep[]> rows(new png_bytep[height]);
    for (unsigned int y = 0; y < height; y++)
    {
        rows[y] = reinterpret_cast<png_bytep>(buffer.data() + y * rowLen);
    }

    pngCall(png, [&]() {
        png_read_image(png, rows.get());
    });

    png_bytep paletteTrans = nullptr;
    int numTransColors = 0;
    if (color_type & PNG_COLOR_MASK_ALPHA
        || (color_type == PNG_COLOR_TYPE_PALETTE
            && png_get_valid(png, pnginfo, PNG_INFO_tRNS)
            && png_get_tRNS(png, pnginfo, &paletteTrans, &numTransColors, NULL)))
    {
        // Handle alpha channel and create smask
        charbuff smask((size_t)width * height);
        png_uint_32 smaskIndex = 0;
        if (color_type == PNG_COLOR_TYPE_PALETTE)
        {
            for (png_uint_32 r = 0; r < height; r++)
            {
                png_bytep row = rows[r];
                for (png_uint_32 c = 0; c < width; c++)
                {
                    png_byte color;
                    switch (depth)
                    {
                        case 8:
                            color = row[c];
                            break;
                        case 4:
                            // Sub-byte samples are packed MSB first
                            color = c % 2 ? row[c / 2] & 0xF : row[c / 2] >> 4;
                            break;
                        case 2:
                            color = (row[c / 4] >> (3 - c % 4) * 2) & 3;
                            break;
                        case 1:
                            color = (row[c / 8] >> (7 - c % 8)) & 1;
                            break;
                        default:
                            PODOFO_RAISE_ERROR(PdfErrorCode::InvalidEnumValue);
                    }

                    smask[smaskIndex++] = color < numTransColors ? paletteTrans[color] : 0xFF;
                }
            }
        }
        else if (color_type == PNG_COLOR_TYPE_RGB_ALPHA)
        {
            for (png_uint_32 r = 0; r < height; r++)
            {
                png_bytep row = rows[r];
                for (png_uint_32 c = 0; c < width; c++)
                {
                    memmove(buffer.data() + 3 * smaskIndex, row + 4 * c, 3); // 3 byte for rgb
                    smask[smaskIndex++] = row[c * 4 + 3]; // 4th byte for alpha
                }
            }
            len = 3 * (size_t)width * height;
        }
        else if (color_type == PNG_COLOR_TYPE_GRAY_ALPHA)
        {
            for (png_uint_32 r = 0; r < height; r++)
            {
                png_bytep row = rows[r];
                for (png_uint_32 c = 0; c < width; c++)
                {
                    buffer[smaskIndex] = row[c * 2]; // 1 byte for gray
                    smask[smaskIndex++] = row[c * 2 + 1]; // 2nd byte for alpha
                }
            }
            len = (size_t)width * height;
        }
        PdfImageInfo smaksInfo;
        smaksInfo.Width = (unsigned)width;
        smaksInfo.Height = (unsigned)height;
        smaksInfo.BitsPerComponent = (unsigned char)depth;
        smaksInfo.ColorSpace = PdfColorSpaceFilterFactory::GetDeviceGrayInstancePtr();

        auto smakeImage = GetDocument().CreateImage();
        smakeImage->SetDataRaw(smask, smaksInfo);
        SetSoftMask(*smakeImage);
    }

    info.Width = (unsigned)width;
    info.Height = (unsigned)height;
    info.BitsPerComponent = (unsigned char)depth;
    // Set color space
    if (color_type == PNG_COLOR_TYPE_PALETTE)
    {
        png_color* colors;
        int colorCount;
        png_get_PLTE(png, pnginfo, &colors, &colorCount);

        charbuff data(colorCount * 3);
        for (int i = 0; i < colorCount; i++, colors++)
        {
            data[3 * i + 0] = colors->red;
            data[3 * i + 1] = colors->green;
            data[3 * i + 2] = colors->blue;
        }

        info.ColorSpace = PdfColorSpaceInitializer(std::make_shared<PdfColorSpaceFilterIndexed>(
            PdfColorSpaceInitializer(PdfColorSpaceFilterFactory::GetDeviceRGBInstancePtr()),
            colorCount, std::move(data)));
    }
    else if (color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_GRAY_ALPHA)
    {
        info.ColorSpace = PdfColorSpaceFilterFactory::GetDeviceGrayInstancePtr();
    }
    else
    {
        info.ColorSpace = PdfColorSpaceFilterFactory::GetDeviceRGBInstancePtr();
    }
}

void createPngContext(png_structp& png, png_infop& pnginfo)
{
    png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (png == nullptr)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidHandle, "png_create_read_struct");

    pnginfo = png_create_info_struct(png);
    if (pnginfo == nullptr)
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidHandle, "png_create_info_struct");
}

#endif // PODOFO_HAVE_PNG_LIB

unique_ptr<PdfXObjectForm> PdfImage::getTransformation(PdfImageOrientation orientation)
{
    Matrix transformation;
    switch (orientation)
    {
        case PdfImageOrientation::TopRight:
            transformation = Matrix(-1, 0, 0, 1, m_Width, 0);
            break;
        case PdfImageOrientation::BottomRight:
            transformation = Matrix(-1, 0, 0, -1, m_Width, m_Height);
            break;
        case PdfImageOrientation::BottomLeft:
            transformation = Matrix(1, 0, 0, -1, 0, m_Height);
            break;
        case PdfImageOrientation::LeftTop:
            transformation = Matrix(0, 1, -1, 0, m_Height, 0);
            break;
        case PdfImageOrientation::RightTop:
            transformation = Matrix(0, 1, 1, 0, 0, 0);
            break;
        case PdfImageOrientation::RightBottom:
            transformation = Matrix(0, -1, 1, 0, 0, m_Width);
            break;
        case PdfImageOrientation::LeftBottom:
            transformation = Matrix(0, -1, -1, 0, m_Height, m_Width);
            break;
        case PdfImageOrientation::TopLeft:
            // This would be the identity matrix, so it requires no transformation
            return nullptr;
        default:
            PODOFO_RAISE_ERROR_INFO(PdfErrorCode::InvalidEnumValue, "Invalid orientation");
    }

    auto actualXobj = GetDocument().CreateXObjectForm(GetRect());
    static_cast<PdfResourceOperations&>(actualXobj->GetOrCreateResources()).AddResource(PdfResourceType::XObject, "XOb1"_n, GetObject());
    PdfStringStream sstream;
    PoDoFo::WriteOperator_Do(sstream, "XOb1");
    actualXobj->GetObject().GetOrCreateStream().SetData(sstream.GetString());

    return actualXobj;
}

void PdfImage::SetChromaKeyMask(int64_t r, int64_t g, int64_t b, int64_t threshold)
{
    PdfArray array;
    array.Add(r - threshold);
    array.Add(r + threshold);
    array.Add(g - threshold);
    array.Add(g + threshold);
    array.Add(b - threshold);
    array.Add(b + threshold);

    this->GetDictionary().AddKey("Mask"_n, array);
}

void PdfImage::SetInterpolate(bool value)
{
    this->GetDictionary().AddKey("Interpolate"_n, value);
}

Rect PdfImage::GetRect() const
{
    return Rect(0, 0, m_Width, m_Height);
}

size_t PdfImage::getBufferSize(PdfPixelFormat format) const
{
    // 64-bit, so the product of the dimensions can't wrap to a smaller buffer
    uint64_t size;
    switch (format)
    {
        case PdfPixelFormat::RGBA:
        case PdfPixelFormat::BGRA:
        case PdfPixelFormat::ARGB:
        case PdfPixelFormat::ABGR:
            size = 4 * (uint64_t)m_Width * m_Height;
            break;
        case PdfPixelFormat::RGB24:
        case PdfPixelFormat::BGR24:
            size = 4 * ((3 * (uint64_t)m_Width + 3) / 4) * m_Height;
            break;
        case PdfPixelFormat::Grayscale:
            size = 4 * (((uint64_t)m_Width + 3) / 4) * m_Height;
            break;
        default:
            PODOFO_RAISE_ERROR(PdfErrorCode::InvalidEnumValue);
    }

    if (size > numeric_limits<size_t>::max())
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::ValueOutOfRange, "The image buffer size {} is too big", size);

    return (size_t)size;
}

void fetchPDFScanLineRGB(unsigned char* dstScanLine, unsigned width, const unsigned char* srcScanLine, PdfPixelFormat srcPixelFormat)
{
    switch (srcPixelFormat)
    {
        case PdfPixelFormat::BGR24:
        case PdfPixelFormat::BGRA:
        {
            for (unsigned i = 0; i < width; i++)
            {
                dstScanLine[i * 3 + 0] = srcScanLine[i * 3 + 2];
                dstScanLine[i * 3 + 1] = srcScanLine[i * 3 + 1];
                dstScanLine[i * 3 + 2] = srcScanLine[i * 3 + 0];
            }
            break;
        }
        case PdfPixelFormat::ABGR:
        {
            for (unsigned i = 0; i < width; i++)
            {
                dstScanLine[i * 3 + 0] = srcScanLine[i * 3 + 3];
                dstScanLine[i * 3 + 1] = srcScanLine[i * 3 + 2];
                dstScanLine[i * 3 + 2] = srcScanLine[i * 3 + 1];
            }
            break;
        }
        default:
            PODOFO_RAISE_ERROR_INFO(PdfErrorCode::UnsupportedPixelFormat, "Unsupported pixel format");
    }
}

void invalidateImageInfo(PdfImageInfo& info)
{
    info.Width = 0;
    info.Height = 0;
    info.Filters = nullptr;
    info.BitsPerComponent = 0;
    info.ColorSpace = { };
    info.DecodeArray.clear();
    info.Orientation = PdfImageOrientation::Unknown;
}

void checkImageDimensions(unsigned width, unsigned height)
{
    // NOTE: Apply the limit of the dimensions read from an image dictionary,
    // which are stored in 16 bits
    if (width > numeric_limits<uint16_t>::max() || height > numeric_limits<uint16_t>::max())
    {
        PODOFO_RAISE_ERROR_INFO(PdfErrorCode::UnsupportedImageFormat,
            "Unsupported image dimensions {}x{}", width, height);
    }
}
