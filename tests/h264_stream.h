// A small H.264 encoder for made-up videos: every macroblock holds its own samples (I_PCM), so the decoded pixels are known exactly.
#pragma once

#include <cstdint>
#include <vector>

namespace h264 {

// Planar 4:2:0, as large as the visible part of the video.
struct Picture {
    int width = 0, height = 0;
    std::vector<uint8_t> luma, cb, cr;

    int ChromaWidth() const { return (width + 1) / 2; }
    int ChromaHeight() const { return (height + 1) / 2; }
    bool operator==(const Picture&) const = default;
};

// Every row, column and plane differs, and so do two pictures of different seeds.
inline Picture Pattern(int width, int height, int seed) {
    Picture picture{width, height, {}, {}, {}};
    const auto fill = [seed](std::vector<uint8_t>& plane, int w, int h, int salt) {
        plane.resize(size_t(w) * h);
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) plane[size_t(y) * w + x] = uint8_t(16 + (x * 7 + y * 13 + x * y / 5 + seed * 31 + salt) % 220);
        }
    };
    fill(picture.luma, width, height, 0);
    fill(picture.cb, picture.ChromaWidth(), picture.ChromaHeight(), 53);
    fill(picture.cr, picture.ChromaWidth(), picture.ChromaHeight(), 149);
    return picture;
}

class Bits {
public:
    void Put(uint32_t value, int count) {
        while (count-- > 0) {
            if (!(used_++ % 8)) bytes_.push_back(0);
            bytes_.back() |= uint8_t(((value >> count) & 1) << (7 - (used_ - 1) % 8));
        }
    }
    void Unsigned(uint32_t value) {
        int size = 0;
        while ((value + 1) >> (size + 1)) ++size;
        Put(0, size);
        Put(value + 1, size + 1);
    }
    void Align() {
        while (used_ % 8) Put(0, 1);
    }
    void End() {
        Put(1, 1);
        Align();
    }
    // Start code, header, and a 3 wherever the payload would look like a start code.
    void Append(std::vector<uint8_t>& stream, uint8_t header) const {
        stream.insert(stream.end(), {0, 0, 0, 1, header});
        int zeros = 0;
        for (const uint8_t byte : bytes_) {
            if (zeros >= 2 && byte <= 3) {
                stream.push_back(3);
                zeros = 0;
            }
            stream.push_back(byte);
            zeros = byte ? 0 : zeros + 1;
        }
    }

private:
    std::vector<uint8_t> bytes_;
    size_t used_ = 0;
};

// Baseline profile, one reference picture, pictures shown in the order they are stored. Sizes are even.
class Encoder {
public:
    Encoder(int width, int height) : width_(width), height_(height), columns_((width + 15) / 16), rows_((height + 15) / 16) {}

    // A picture that needs no other, with the parameters of the video before it.
    std::vector<uint8_t> Key(const Picture& picture) {
        std::vector<uint8_t> stream;
        Parameters(stream);
        Bits slice;
        slice.Unsigned(0);
        slice.Unsigned(7);
        slice.Unsigned(0);
        slice.Put(0, 4);
        slice.Unsigned(keys_++ % 2);
        slice.Put(0, 2);
        slice.Unsigned(0);
        slice.Unsigned(1);
        for (int row = 0; row < rows_; ++row) {
            for (int column = 0; column < columns_; ++column) Samples(slice, picture, column, row);
        }
        slice.End();
        slice.Append(stream, 0x65);
        number_ = 1;
        return stream;
    }

    // A picture that repeats the one before it.
    std::vector<uint8_t> Same() {
        std::vector<uint8_t> stream;
        Bits slice;
        slice.Unsigned(0);
        slice.Unsigned(5);
        slice.Unsigned(0);
        slice.Put(uint32_t(number_++ % 16), 4);
        slice.Put(0, 3);
        slice.Unsigned(0);
        slice.Unsigned(1);
        slice.Unsigned(uint32_t(columns_ * rows_));
        slice.End();
        slice.Append(stream, 0x61);
        return stream;
    }

private:
    void Parameters(std::vector<uint8_t>& stream) const {
        Bits sequence;
        sequence.Put(66, 8);
        sequence.Put(0xC0, 8);
        sequence.Put(40, 8);
        sequence.Unsigned(0);
        sequence.Unsigned(0);
        sequence.Unsigned(2);
        sequence.Unsigned(1);
        sequence.Put(0, 1);
        sequence.Unsigned(uint32_t(columns_ - 1));
        sequence.Unsigned(uint32_t(rows_ - 1));
        sequence.Put(3, 2);
        const int right = columns_ * 16 - width_, bottom = rows_ * 16 - height_;
        sequence.Put(right || bottom, 1);
        if (right || bottom) {
            for (const int cut : {0, right / 2, 0, bottom / 2}) sequence.Unsigned(uint32_t(cut));
        }
        sequence.Put(0, 1);
        sequence.End();
        sequence.Append(stream, 0x67);

        Bits pictures;
        pictures.Unsigned(0);
        pictures.Unsigned(0);
        pictures.Put(0, 2);
        for (int i = 0; i < 3; ++i) pictures.Unsigned(0);
        pictures.Put(0, 3);
        for (int i = 0; i < 3; ++i) pictures.Unsigned(0);
        pictures.Put(4, 3);
        pictures.End();
        pictures.Append(stream, 0x68);
    }

    static void Block(Bits& slice, const std::vector<uint8_t>& plane, int width, int height, int left, int top, int size) {
        for (int y = top; y < top + size; ++y) {
            for (int x = left; x < left + size; ++x) slice.Put(x < width && y < height ? plane[size_t(y) * width + x] : 128, 8);
        }
    }

    static void Samples(Bits& slice, const Picture& picture, int column, int row) {
        slice.Unsigned(25);
        slice.Align();
        Block(slice, picture.luma, picture.width, picture.height, column * 16, row * 16, 16);
        Block(slice, picture.cb, picture.ChromaWidth(), picture.ChromaHeight(), column * 8, row * 8, 8);
        Block(slice, picture.cr, picture.ChromaWidth(), picture.ChromaHeight(), column * 8, row * 8, 8);
    }

    int width_, height_, columns_, rows_;
    uint32_t keys_ = 0;
    int number_ = 0;
};

} // namespace h264
