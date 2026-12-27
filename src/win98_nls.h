// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "win98_arrays.h"
namespace Win98NlsComposite { class UnicodeTable; }
namespace Win98NlsDecompose { class UnicodeTable; }
namespace Win98Nls
{
using U = unsigned;
struct Table
{
    const unsigned char *data = nullptr;
    U size = 0;
    U Half(U offset) const
    {
        return data && offset <= size && size - offset >= 2 ? data[offset] | U(data[offset + 1]) << 8 : 0;
    }
    U Offset(U index) const { return (Half(index * 4) | Half(index * 4 + 2) << 16) * 2; }
    bool Multibyte() const { return Half(0) == 1; }
    bool Lead(U byte) const
    {
        U rows = Offset(4);
        return byte < 256 && rows && Half(rows + byte * 2);
    }
    // A two-byte character is passed as (lead << 8) | trail. The row
    // offsets of a Win98 DBCS file are in words relative to table 4.
    U Wide(U byte, bool glyphs = false) const
    {
        if (byte > 255)
        {
            U rows = Offset(4), row = Lead(byte >> 8) ? Half(rows + (byte >> 8) * 2) : 0;
            return row ? Half(rows + (row + (byte & 255)) * 2) : Half(Offset(1) + 4);
        }
        U table = glyphs && Offset(3) ? Offset(3) : Offset(2);
        return Half(table + byte * 2);
    }
    U Narrow(U character) const
    {
        U table = Offset(5), first = Half(table + ((character & 65535) >> 8) * 2);
        U second = Half(table + (first + ((character >> 4) & 15)) * 2);
        return Half(table + (second + (character & 15)) * 2) & (Multibyte() ? 65535 : 255);
    }
    bool Valid() const
    {
        if (!data || size < 512 || Half(0) > 1 || Half(2)) return false;
        for (U i = 1; i <= 5; ++i)
        {
            const U words = (Half(i * 4) | Half(i * 4 + 2) << 16);
            if (!words && (i == 3 || (i == 4 && !Multibyte()))) continue;
            if (!words || words > (size - (i == 1 ? 22 : 512)) / 2) return false;
        }
        if (Half(Offset(1)) != 1 + U(Multibyte())) return false;
        if (Multibyte())
        {
            const U rows = Offset(4);
            for (U i = 0; i < 256; ++i)
            {
                U row = Half(rows + 2 * i);
                if (row && (row < 256 || row > (size - rows - 512) / 2)) return false;
            }
        }
        return true;
    }
};
struct Environment : Win98Arrays::Memory
{
    virtual U Ansi() = 0;
    virtual U Oem() = 0;
    virtual const Table *CodePage(U) = 0;
    virtual const Win98NlsComposite::UnicodeTable *Unicode() { return nullptr; }
    virtual const Win98NlsDecompose::UnicodeTable *Decomposition() { return nullptr; }
    virtual void Error(U) = 0;
    virtual void Unsupported(const char *) = 0;
};
// Native KERNEL32 SBCS, DBCS and historical Win98 UTF-8 conversion paths.
U Call(Environment &, U ordinal, const U *args);
} // namespace Win98Nls
