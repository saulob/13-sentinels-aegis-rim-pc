// SPDX-License-Identifier: GPL-2.0-or-later
// tsr: guest descriptors that no host conversion accepts become the null resource of their
// kind, where they are read, so every renderer and the shader compiler see the same one.

#pragma once

#include "common/types.h"
#include "video_core/amdgpu/pixel_format.h"

namespace AmdGpu {
struct Buffer;
struct Sampler;
} // namespace AmdGpu

namespace AmdGpu::GuestDescriptors {

enum class Kind : u32 { VertexBuffer, FormattedBuffer, Sampler, BorderColor, Image, ColorBuffer };
inline constexpr u32 NumKinds = 6;
/// Distinct rejections of a kind written out; later ones only add to the totals.
inline constexpr u32 MostNotes = 8;

/// `slot` tells the descriptors of one shader apart.
void CheckVertexBuffer(Buffer& buffer, u64 shader, u64 slot) noexcept;
/// The null buffer for a formatted V# whose number conversion does not exist.
void CheckBufferConversion(Buffer& buffer, u64 shader, u64 slot) noexcept;
/// False when the formatted load/store lowering cannot express this pair; `sharp` is for the log.
bool CheckBufferFormat(const Buffer& sharp, DataFormat data_format, NumberFormat num_format,
                       u64 shader, u64 slot) noexcept;
void CheckSampler(Sampler& sampler, u64 shader, u64 slot) noexcept;
bool ReadBorderColor(VAddr table, u32 index, float (&color)[4]) noexcept;
void RejectBorderColor(VAddr table, u32 index) noexcept;

bool HasHostFormat(DataFormat data_format, NumberFormat num_format) noexcept;
void RejectImage(u64 address, DataFormat data_format, NumberFormat num_format) noexcept;
void RejectColorBuffer(u32 target, DataFormat data_format, NumberFormat num_format) noexcept;

u64 Rejections(Kind kind) noexcept;
u64 Recoveries() noexcept;
void Reset() noexcept;

} // namespace AmdGpu::GuestDescriptors
