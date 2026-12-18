#pragma once
// Writes tags for the "Edit Tags" dialog (app/dialogs/TagDialog.cpp): MP3 (ID3v2, and the ID3v1 copy at the
// end), FLAC, Ogg Vorbis, Opus and MP4 / M4A.
//
// Only the edited fields are replaced. Every other frame, comment, picture and atom stays byte for byte:
// Windows' own writer drops the lyrics, the comment and the ReplayGain values of an ID3v2.4 tag.
//
// The change is planned first (PlanTags, no I/O but reading), read back through TagReader, and only then
// written. Where the new tag fits the room of the old one (the padding) a few kilobytes are written in place.
// An MP4 gets its new index at the end and then one write that retires the old one, so the file is whole at
// every moment and a film of 10 GB is not copied. Anything else goes to a file beside it that takes its place.
#include "TagReader.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace library {

struct TagEdit {  // what is not set stays; an empty text and a 0 remove the field
    std::optional<std::wstring> title, artist, album, albumArtist, genre;
    std::optional<int> year, track, trackTotal, disc, discTotal;
    enum class Cover : uint8_t { Keep, Remove, Set } cover = Cover::Keep;
    std::vector<uint8_t> picture;  // with Set: a JPEG or PNG file

    bool Empty() const {
        return !title && !artist && !album && !albumArtist && !genre && !year && !track && !trackTotal && !disc &&
               !discTotal && cover == Cover::Keep;
    }
};

// New bytes for parts of a file, in the order of their offsets.
struct FilePatch {
    struct Part {
        uint64_t at = 0, cut = 0;  // in the file as it is
        std::vector<uint8_t> put;
    };
    std::vector<Part> parts;
    // Every part keeps its size, or stands at the end of the file: nothing else moves.
    bool InPlace(uint64_t fileSize) const;
};

// The file as it will be, without writing it.
class PatchedSource : public ByteSource {
public:
    PatchedSource(ByteSource& src, const FilePatch& patch);
    uint64_t Size() const override { return size_; }
    size_t Read(uint64_t offset, void* buf, size_t n) override;

private:
    struct Piece {
        uint64_t to, size, from;     // `from` in the source, or in `put`
        const uint8_t* put;          // nullptr: the source
    };
    ByteSource& src_;
    std::vector<Piece> pieces_;
    uint64_t size_ = 0;
};

// By the extension: the formats PlanTags writes.
bool WritesTags(std::wstring_view path);
// False when the format isn't written here or the file is too odd to change safely.
bool PlanTags(ByteSource& src, const TagEdit& edit, FilePatch* patch);

enum class TagWrite : uint8_t { Ok, Unsupported, Failed };  // Failed: read-only, in use, no room; the file is as it was
// Blocks; any thread.
TagWrite WriteTags(const std::wstring& path, const TagEdit& edit);

}  // namespace library
