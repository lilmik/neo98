// SPDX-License-Identifier: GPL-2.0-or-later
package io.flutter.embedding.android;

import java.util.Map;

/** Physical key mappings used by the host-side test cases. */
public final class KeyboardMap {
    public static final Map<Long, Long> scanCodeToPhysical = Map.ofEntries(
            Map.entry(30L, 0x70004L), // A
            Map.entry(48L, 0x70005L), // B
            Map.entry(34L, 0x7000aL), // G
            Map.entry(15L, 0x7002bL), // Tab
            Map.entry(29L, 0x700e0L), // Left Ctrl
            Map.entry(42L, 0x700e1L), // Left Shift
            Map.entry(56L, 0x700e2L), // Left Alt
            Map.entry(125L, 0x700e3L), // Left Meta
            Map.entry(97L, 0x700e4L), // Right Ctrl
            Map.entry(54L, 0x700e5L), // Right Shift
            Map.entry(100L, 0x700e6L), // Right Alt
            Map.entry(126L, 0x700e7L), // Right Meta
            Map.entry(114L, 0xc00eaL), // Volume Down
            Map.entry(183L, 0x70068L)); // F13
}
