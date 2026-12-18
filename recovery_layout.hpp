#pragma once
// Research guest ABI, not console physical addresses. All payloads are NX.
namespace stage_layout
{
constexpr unsigned base = 2u << 20;
constexpr unsigned capacity = 1792u << 20;
constexpr unsigned offsets[] = {65536, 128u << 20, 224u << 20, capacity};
constexpr unsigned count = 3;
} // namespace stage_layout
