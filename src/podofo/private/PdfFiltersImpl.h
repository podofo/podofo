// SPDX-FileCopyrightText: 2007 Dominik Seichter <domseichter@web.de>
// SPDX-License-Identifier: LGPL-2.0-or-later OR MPL-2.0

#ifndef PDF_FILTERS_PRIVATE_H
#define PDF_FILTERS_PRIVATE_H

/// @file PdfFiltersPrivate.h
///
/// Provides implementations of various PDF stream filters.
///
/// This is an internal header. It should not be included in podofo.h, and
/// should not be included directly by client applications. These filters should
/// only be accessed through the factory interface in PdfFilters.h .

#include "PdfFilter.h"

#ifdef ZLIB_WINAPI
// It appears zlib.h can include <windows.h> when ZLIB_WINAPI is defined,
// which causes usual issues with unwanted macros like GetObject().
// We early workaround them here, before including zlib.h
// See https://github.com/podofo/podofo/issues/314#issuecomment-3864027624
#include "WindowsLeanMean.h"
#endif // ZLIB_WINAPI

#include <zlib.h>

namespace PoDoFo {

class PdfPredictorDecoder;
class OutputStreamDevice;

/// The ascii hex filter.
class PdfHexFilter final : public PdfFilter
{
public:
    PdfHexFilter();

    inline bool CanEncode() const override { return true; }

    void EncodeBlockImpl(const char* buffer, size_t len) override;

    inline bool CanDecode() const override { return true; }

    void BeginDecodeImpl(const PdfDictionary*) override;

    void DecodeBlockImpl(const char* buffer, size_t len) override;

    void EndDecodeImpl() override;

    inline PdfFilterType GetType() const override { return PdfFilterType::ASCIIHexDecode; }

private:
    char m_DecodedByte;
    bool m_ReadingLow;
    bool m_EndReached;
};

/// The Ascii85 filter.
class PdfAscii85Filter final : public PdfFilter
{
public:
    PdfAscii85Filter();

    inline bool CanEncode() const override { return true; }

    void BeginEncodeImpl() override;

    void EncodeBlockImpl(const char* buffer, size_t len) override;

    void EndEncodeImpl() override;

    inline bool CanDecode() const override { return true; }

    void BeginDecodeImpl(const PdfDictionary*) override;

    void DecodeBlockImpl(const char* buffer, size_t len) override;

    void EndDecodeImpl() override;

    inline PdfFilterType GetType() const override { return PdfFilterType::ASCII85Decode; }

private:
    void EncodeTuple(unsigned tuple, int bytes);
    void WidePut(unsigned tuple, int bytes) const;

private:
    int m_count;
    unsigned m_tuple;
    bool m_endReached;
};

/// The Flate filter.
class PdfFlateFilter final : public PdfFilter
{
    static constexpr unsigned BUFFER_SIZE = 4096;

public:
    PdfFlateFilter();

    ~PdfFlateFilter();

    inline bool CanEncode() const override { return true; }

    void BeginEncodeImpl() override;

    void EncodeBlockImpl(const char* buffer, size_t len) override;

    void EndEncodeImpl() override;

    inline bool CanDecode() const override { return true; }

    void BeginDecodeImpl(const PdfDictionary* decodeParms) override;

    void DecodeBlockImpl(const char* buffer, size_t len) override;

    void EndDecodeImpl() override;

    inline PdfFilterType GetType() const override { return PdfFilterType::FlateDecode; }

private:
    void EncodeBlockInternal(const char* buffer, size_t len, int nMode);
    void endStream();

private:
    enum class StreamState : uint8_t
    {
        None = 0,
        Deflating,
        Inflating,
    };

private:
    unsigned char m_buffer[BUFFER_SIZE];

    z_stream m_stream;
    StreamState m_streamState;
    std::unique_ptr<PdfPredictorDecoder> m_Predictor;
};

/// The RLE filter.
class PdfRLEFilter final : public PdfFilter
{
public:
    PdfRLEFilter();

    inline bool CanEncode() const override { return false; }

    void EncodeBlockImpl(const char* buffer, size_t len) override;

    inline bool CanDecode() const override { return true; }

    void BeginDecodeImpl(const PdfDictionary*) override;

    void DecodeBlockImpl(const char* buffer, size_t len) override;

    inline PdfFilterType GetType() const override { return PdfFilterType::RunLengthDecode; }

private:
    int m_CodeLen;
    bool m_AwaitingControlByte;
    bool m_endReached;
};

/// The LZW filter.
class PdfLZWFilter final : public PdfFilter
{
    struct TLzwItem
    {
        std::vector<unsigned char> value;
    };

    using TLzwTable = std::vector<TLzwItem>;
    using TILzwTable = TLzwTable::iterator;
    using TCILzwTable = TLzwTable::const_iterator;

public:
    PdfLZWFilter();

    ~PdfLZWFilter();

    inline bool CanEncode() const override { return false; }

    void EncodeBlockImpl(const char* buffer, size_t len) override;

    inline bool CanDecode() const override { return true; }

    void BeginDecodeImpl(const PdfDictionary*) override;

    void DecodeBlockImpl(const char* buffer, size_t len) override;

    void EndDecodeImpl() override;

    inline PdfFilterType GetType() const override { return PdfFilterType::LZWDecode; }

private:
    void InitTable();

private:
    static const unsigned short s_masks[4];
    static const unsigned short s_clear;
    static const unsigned short s_eod;

    TLzwTable m_table;

    unsigned m_mask;
    unsigned m_code_len;
    unsigned char m_character;

    // Bits of an incomplete code, previous code and end marker, carried to the next block
    uint32_t m_codeBuff;
    unsigned m_codeBuffSize;
    uint32_t m_old;
    bool m_endReached;

    std::unique_ptr<PdfPredictorDecoder> m_Predictor;
};

/// The crypt filter.
class PdfCryptFilter final : public PdfFilter
{
public:
    PdfCryptFilter();

    inline bool CanEncode() const override { return false; }

    void EncodeBlockImpl(const char* buffer, size_t len) override;

    inline bool CanDecode() const override { return true; }

    void BeginDecodeImpl(const PdfDictionary*) override;

    void DecodeBlockImpl(const char* buffer, size_t len) override;

    inline PdfFilterType GetType() const override { return PdfFilterType::Crypt; }
};

}

#endif // PDF_FILTERS_PRIVATE_H
