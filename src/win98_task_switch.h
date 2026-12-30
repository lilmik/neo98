// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "win98_activation.h"

namespace Win98TaskSwitch
{
// USER's task-switch walk follows the desktop Z order in either direction.
// An owner tree contributes its visible last active popup, including modal
// dialogs. If that popup has subsequently been hidden, the visible owner
// remains a candidate. The host supplies shell window exclusions.
template<class Excluded>
unsigned Next(const Win98Activation::Environment &e, unsigned foreground, bool backward, Excluded excluded)
{
    using namespace Win98Activation;
    const unsigned start = Root(e, foreground);
    const unsigned owner = OwnerRoot(e, start);
    const unsigned first = e.Read(e.globals.desktop).first;
    unsigned current = start;
    for (unsigned n = 0; n < e.Capacity(); ++n)
    {
        if (backward)
        {
            current = current && current != e.globals.desktop ? Previous(e, current, current) : 0;
            if (!current)
                current = Previous(e, 0, first);
        }
        else
        {
            current = current && current != e.globals.desktop ? e.Read(current).next : first;
            if (!current)
                current = first;
        }
        if (!current || current == start)
            return 0;
        const unsigned root = OwnerRoot(e, current);
        if (root == owner || root == e.globals.desktop || !e.Valid(root))
            continue;
        if (excluded(root) || excluded(current))
            continue;
        // Run is owned by an invisible WS_EX_TOOLWINDOW helper. It
        // represents that owner group even though the helper cannot.
        if ((e.Read(current).extended & 0x80) ||
            ((e.Read(root).style & 0x10000000) && (e.Read(root).extended & 0x80)))
            continue;
        if (Refuses(e, current))
            continue;
        const unsigned popup = Popup(e, root);
        const unsigned representative = e.Valid(popup) && (e.Read(popup).style & 0x10000000) ? popup : root;
        if (current == representative)
            return current;
    }
    return 0;
}
}
