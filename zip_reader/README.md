# zip_reader

A small zip reader and writer for C++17 programs. Two files (`zip_reader.h`,
`zip_reader.cpp`), standard library only. It also exports the raw DEFLATE
decoder and encoder and the CRC-32 that the PNG loader uses.

## What it supports

* **Reading:** Stored and Deflate entries, CRC-32 checked. Zip64 records are
  read (some tools write them even for small files). Folder entries are left
  out of the entry list.
* **Writing:** create a zip or add to / replace entries in an existing one. New
  entries are Deflate, or Stored when that is not smaller. The new archive is
  written to `<zip>.tmp<unique>` next to the target and renamed over it, so a
  failed write never damages an existing zip.
* **Raw DEFLATE** encoder (LZ77 with hash chains; each block is the smallest of
  stored, fixed-Huffman and dynamic-Huffman) and decoder, no zlib header.

## What it does not support

* Encrypted entries (including WinZip AES) and compression methods other than
  Stored and Deflate (Deflate64, bzip2, LZMA, ...). `error()` says which
  (`Encrypted`, `UnsupportedMethod`), and `errorText()` names the method.
* Writing Zip64: more than 65535 entries, or an entry or archive over
  0xFFFFFFFE bytes, fails with `TooLarge`. An existing archive that uses Zip64
  fields is refused by `ZipWriter` (`TooLarge`) rather than rewritten wrongly.
* When appending, existing entries are carried over as raw compressed bytes with
  their method, CRC, sizes, DOS time and names; their comments and most extra
  fields are dropped (the WinZip AES field is kept).

## API

```cpp
enum class ZipError { None, OpenFailed, TooLarge, NotZip, Corrupt, NoEntry, Encrypted,
                      UnsupportedMethod, BadData, CrcMismatch, BadName, WriteFailed };
const char* zipErrorText(ZipError);          // static text
const char* zipMethodName(uint16_t method);  // "Deflate64", "bzip2", "LZMA", ...; nullptr if unknown

struct ZipEntry { std::string name; uint32_t crc; uint64_t size, compressedSize;
                  uint16_t method; bool encrypted; uint64_t localOffset; };

class ZipArchive {
    bool open(const std::filesystem::path&);          // keeps the file open, reads on demand
    bool openMemory(const uint8_t* data, size_t size); // copies the image (max 2 GB)
    void close();
    const std::vector<ZipEntry>& entries() const;
    const ZipEntry* find(std::string_view name) const;  // case-insensitive, '\' == '/', bare name matches in a folder
    const ZipEntry* findCrc(uint32_t crc) const;
    bool read(const ZipEntry&, std::vector<uint8_t>& out);  // decompresses and checks the CRC
    ZipError error() const;  std::string errorText() const;
};

class ZipWriter {
    bool open(const std::filesystem::path&, ZipWriteMode mode = ZipWriteMode::Append); // Create | Append
    bool add(std::string_view name, const uint8_t* data, size_t size);  // adds or replaces
    bool close();   // nothing is on disk before this; destroying without close() writes nothing
    ZipError error() const;  std::string errorText() const;
};
bool zipAddFile(const std::filesystem::path& zip, std::string_view name,
                const uint8_t* data, size_t size, ZipError* error = nullptr);   // one call

bool zipReadRom(const std::filesystem::path&, const std::vector<std::string>& extensions,
                std::vector<uint8_t>& out, std::string* entryName = nullptr,
                ZipError* error = nullptr, std::string* errorText = nullptr);
bool zipReadRomFromMemory(const uint8_t*, size_t, /* same arguments */);  // first entry ending in an extension, else the largest

bool zipInflate(const uint8_t* in, size_t inSize, uint8_t* out, size_t outSize);   // output size must match exactly
bool zipInflate(..., size_t& consumed);          // also reports the raw stream bytes used
bool zipDeflate(const uint8_t* in, size_t inSize, std::vector<uint8_t>& out);
uint32_t zipCrc32(const uint8_t*, size_t);
uint32_t zipCrc32Update(uint32_t previous, const uint8_t*, size_t);   // start with 0
```

Names given to `ZipWriter::add` are stored with `/`. A name that is empty, longer
than 65535 bytes, ends in a separator, is absolute (leading separator or `C:`),
or has a `..` component fails with `BadName`.

## Limits

* `openMemory` images up to 2 GB; a file opened by path has no archive size limit
  (64-bit offsets).
* A central directory over 1 GiB is refused (`TooLarge`); a single entry is
  limited to 2 GB uncompressed (2 GiB less 16 bytes). `read` holds the whole
  entry in memory, and for a file opened by path the compressed bytes as well,
  so a large Deflate entry needs its compressed plus its uncompressed size.
* Every offset and size is checked against the real archive size; a short read
  is `Corrupt`.

## Thread safety

The free functions are safe to call from several threads at once. One
`ZipArchive` or `ZipWriter` object is not (like any standard container).

## Dependencies

Standard library only (`<filesystem>`, `<fstream>`). Used by `png_loader`
(`zipInflate`, `zipDeflate`, `zipCrc32`).

## License

MIT (`SPDX-License-Identifier: MIT` in both files).

## Tests

`tests\build_and_run.bat [c++17|c++20]` builds `tests\build\zip_reader_tests.exe`
with MSVC (`/W4`) and runs it; the exit code is nonzero if any check fails. On
Linux: `g++ -std=c++17 -Wall -Wextra -pthread -I. tests/zip_reader_tests.cpp zip_reader.cpp -o /tmp/t && /tmp/t`.

The reader cases come from the older reader-only test in another program; the
rest covers the writer, the DEFLATE encoder, CRC-32 and the error cases.

## Vendoring

Programs vendor byte-identical copies of `zip_reader.h` and `zip_reader.cpp` and
keep them in sync with this master copy in `shared\zip_reader`.
Change the master, run its tests, then copy. AAE vendors them as
`aae/system/util/zip_reader.*`.

One other program currently carries an older, reader-only copy (no `ZipWriter`,
`zipDeflate`, `zipCrc32Update` or `consumed` overload). It has not been brought
in sync with this master yet.
