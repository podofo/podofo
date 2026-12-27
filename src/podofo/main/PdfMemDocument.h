// SPDX-FileCopyrightText: 2006 Dominik Seichter <domseichter@web.de>
// SPDX-FileCopyrightText: 2020 Francesco Pretto <ceztko@gmail.com>
// SPDX-License-Identifier: LGPL-2.0-or-later OR MPL-2.0

#ifndef PDF_MEM_DOCUMENT_H
#define PDF_MEM_DOCUMENT_H

#include <podofo/auxiliary/InputDevice.h>
#include <podofo/auxiliary/OutputDevice.h>

#include "PdfDocument.h"
#include "PdfEncrypt.h"

namespace PoDoFo {

class PdfParser;
class PdfEncryptSession;

/// PdfMemDocument is the core class for reading and manipulating
/// PDF files and writing them back to disk.
///
/// PdfMemDocument was designed to allow easy access to the object
/// structure of a PDF file.
///
/// PdfMemDocument should be used whenever you want to change
/// the object structure of a PDF file.
///
/// When you are only creating PDF files, please use PdfStreamedDocument
/// which is usually faster for creating PDFs.
///
/// @see PdfDocument
/// @see PdfStreamedDocument
/// @see PdfParser
class PODOFO_API PdfMemDocument final : public PdfDocument
{
    PODOFO_PRIVATE_FRIEND(class PdfWriter);

public:
    /// Construct a new PdfMemDocument
    PdfMemDocument();

    PdfMemDocument(std::shared_ptr<InputStreamDevice> device, const std::string_view& password);

    PdfMemDocument(std::shared_ptr<InputStreamDevice> device, PdfLoadOptions opts = PdfLoadOptions::None, const std::string_view& password = { });

    /// Construct a copy of the given document
    PdfMemDocument(const PdfMemDocument& rhs);

    ~PdfMemDocument();

    /// Load a PdfMemDocument from a file
    ///
    /// @param filename filename of the file which is going to be parsed/opened
    /// @param password optional password for encrypted documents
    ///
    /// @see WriteUpdate, LoadFromBuffer, LoadFromDevice
    void Load(const std::string_view& filename, const std::string_view& password);

    /// Load a PdfMemDocument from a file
    ///
    /// @param filename filename of the file which is going to be parsed/opened
    /// @param opts load options
    /// @param password optional password for encrypted documents
    ///
    /// @see WriteUpdate, LoadFromBuffer, LoadFromDevice
    void Load(const std::string_view& filename, PdfLoadOptions opts = PdfLoadOptions::None, const std::string_view& password = { });

    /// Load a PdfMemDocument from a buffer in memory
    ///
    /// @param buffer a memory area containing the PDF data
    /// @param password optional password for encrypted documents
    /// @remarks The buffer is not copied and must outlive the document,
    /// as objects are loaded from it lazily
    ///
    /// @see WriteUpdate, Load, LoadFromDevice
    void LoadFromBuffer(const bufferview& buffer, const std::string_view& password);

    /// Load a PdfMemDocument from a buffer in memory
    ///
    /// @param buffer a memory area containing the PDF data
    /// @param opts load options
    /// @param password optional password for encrypted documents
    /// @remarks The buffer is not copied and must outlive the document,
    /// as objects are loaded from it lazily
    ///
    /// @see WriteUpdate, Load, LoadFromDevice
    void LoadFromBuffer(const bufferview& buffer, PdfLoadOptions opts = PdfLoadOptions::None, const std::string_view& password = { });

    /// Load a PdfMemDocument from an input device
    ///
    /// @param device the input device containing the PDF
    /// @param password optional password for encrypted documents
    ///
    /// @see WriteUpdate, Load, LoadFromBuffer
    void Load(std::shared_ptr<InputStreamDevice> device, const std::string_view& password);

    /// Load a PdfMemDocument from an input device
    ///
    /// @param device the input device containing the PDF
    /// @param opts load options
    /// @param password optional password for encrypted documents
    ///
    /// @see WriteUpdate, Load, LoadFromBuffer
    void Load(std::shared_ptr<InputStreamDevice> device, PdfLoadOptions opts = PdfLoadOptions::None, const std::string_view& password = { });
    /// Save the complete document to a file
    ///
    /// @param filename filename of the document
    /// @param opts save options
    ///
    /// @see Save, SaveUpdate
    ///
    /// This is an overloaded member function for your convenience.
    void Save(const std::string_view& filename, PdfSaveOptions opts = PdfSaveOptions::None);

    /// Save the complete document to an output device
    ///
    /// @param device write to this output device
    /// @param opts save options
    ///
    /// @see SaveUpdate
    void Save(OutputStreamDevice& device, PdfSaveOptions opts = PdfSaveOptions::None);

    /// Save the document changes to a file
    ///
    /// @param filename filename of the document
    ///
    /// Writes the document changes to a file as an incremental update.
    /// @param opts save options
    /// The document should be loaded from an existing PDF, otherwise
    /// an exception is thrown.
    ///
    /// Beware when overwriting existing files. Plain file overwrite is allowed
    /// only if the document was loaded with the same filename (and the same overloaded
    /// function), otherwise the destination file cannot be the same as the source file,
    /// because the destination file is truncated first and only then the source file
    /// content is copied into it.
    ///
    /// @see Save, SaveUpdate
    ///
    /// This is an overloaded member function for your convenience.
    void SaveUpdate(const std::string_view& filename, PdfSaveOptions opts = PdfSaveOptions::None);

    /// Save the document changes to an output device
    ///
    /// @param device write to this output device
    ///
    /// Writes the document changes to the output device as an incremental update.
    /// @param opts save options
    /// The document should be loaded from an existing PDF, otherwise
    /// an exception is thrown.
    ///
    /// @see Save, SaveUpdate
    void SaveUpdate(OutputStreamDevice& device, PdfSaveOptions opts = PdfSaveOptions::None);

    /// Encrypt the document during writing.
    ///
    /// @param userPassword the user password (if empty the user does not have
    ///                      to enter a password to open the document)
    /// @param ownerPassword the owner password (if empty the user password is
    ///                       used instead)
    /// @param protection several PdfPermissions values or'ed together to set
    ///                    the users permissions for this document
    /// @param algorithm the revision of the encryption algorithm to be used
    /// @param keyLength the length of the encryption key ranging from 40 to 256 bits
    ///                    (only used if algorithm >= PdfEncryptAlgorithm::RC4V2)
    ///
    /// @see PdfEncrypt
    void SetEncrypted(const std::string_view& userPassword, const std::string_view& ownerPassword,
        PdfPermissions protection = PdfPermissions::Default,
        PdfEncryptionAlgorithm algorithm = PdfEncryptionAlgorithm::AESV3R6,
        PdfKeyLength keyLength = PdfKeyLength::Unknown);

    /// Encrypt the document during writing using a PdfEncrypt object
    ///
    /// @param encrypt an encryption object that will be owned by PdfMemDocument
    void SetEncrypt(std::unique_ptr<PdfEncrypt>&& encrypt);

    bool HasOwnerPermissions() const override;

    const PdfEncrypt* GetEncrypt() const override;

    inline size_t GetMagicOffset() const { return m_MagicOffset; }

    inline bool HasBrokenXRef() const { return m_HasBrokenXRef; }

protected:
    /// Set the PDF Version of the document. Has to be called before Write() to
    /// have an effect.
    /// @param version  version of the pdf document
    void SetPdfVersion(PdfVersion version) override;

    PdfVersion GetPdfVersion() const override;

private:
    PdfMemDocument(bool empty);

private:
    void loadFromDevice(std::shared_ptr<InputStreamDevice>&& device, PdfLoadOptions opts, const std::string_view& password);

    /// Internal method to load all objects from a PdfParser object.
    /// The objects will be removed from the parser and are now
    /// owned by the PdfMemDocument.
    void initFromParser(PdfParser& parser);

    /// Clear all variables that have internal memory usage
    void clear() override;

    void reset() override;

    void beforeWrite(PdfSaveOptions options, bool isUpdate);

    /// Forget the object streams that have no unmodified object left to
    /// preserve, so their containers are collected as garbage
    void pruneCompressedObjectStreams(PdfSaveOptions options);

private:
    PdfMemDocument& operator=(const PdfMemDocument&) = delete;

private:
    PdfVersion m_Version;
    PdfVersion m_InitialVersion;
    bool m_HasXRefStream;
    bool m_HasBrokenXRef;
    bool m_initiallyEncrypted;
    size_t m_MagicOffset;
    size_t m_PrevXRefOffset;
    std::unique_ptr<PdfEncryptSession> m_Encrypt;
    std::shared_ptr<InputStreamDevice> m_device;
};

};


#endif	// PDF_MEM_DOCUMENT_H
