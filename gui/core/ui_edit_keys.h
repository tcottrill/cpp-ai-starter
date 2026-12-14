// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
// Stable identifiers. Platform adapters map their native keys to these values.
namespace UIEditKey
{
    constexpr uint32_t Backspace = 0x08;
    constexpr uint32_t Tab = 0x09;
    constexpr uint32_t Enter = 0x0D;
    constexpr uint32_t Escape = 0x1B;
    constexpr uint32_t PageUp = 0x21;
    constexpr uint32_t PageDown = 0x22;
    constexpr uint32_t End = 0x23;
    constexpr uint32_t Home = 0x24;
    constexpr uint32_t Left = 0x25;
    constexpr uint32_t Up = 0x26;
    constexpr uint32_t Right = 0x27;
    constexpr uint32_t Down = 0x28;
    constexpr uint32_t Delete = 0x2E;
    constexpr uint32_t A = 'A';
    constexpr uint32_t C = 'C';
    constexpr uint32_t X = 'X';
    constexpr uint32_t V = 'V';
    constexpr uint32_t Z = 'Z';
    constexpr uint32_t Y = 'Y';
}
