// SPDX-License-Identifier: GPL-2.0-or-later
package org.neo98.mobile;

import android.view.KeyEvent;

import java.util.HashMap;
import java.util.HashSet;
import java.util.Iterator;
import java.util.Map;
import java.util.Set;

import io.flutter.embedding.android.KeyboardMap;

/** Activity-owned physical keys. Android's system shortcuts stay with Android. */
final class CapturedKeyboard {
    @FunctionalInterface interface Sink { void send(int usage, boolean down); }
    enum Route { FLUTTER, ANDROID, CAPTURED }

    private final Map<Long, Integer> held = new HashMap<>();
    // Keep ownership of releases even after exiting capture. Flutter never
    // received these corresponding downs and must not replay their ups.
    private final Set<Long> consumed = new HashSet<>();
    private final Set<Long> hostChords = new HashSet<>();

    static int usage(KeyEvent event) {
        Long physical = KeyboardMap.scanCodeToPhysical.get((long)event.getScanCode());
        if (physical == null || (physical >>> 16) != 7) return 0;
        int usage = (int)(physical & 0xffff);
        return (usage >= 4 && usage <= 0x65) ||
                (usage >= 0xe0 && usage <= 0xe6 && usage != 0xe3) ? usage : 0;
    }

    private static long identity(KeyEvent event) {
        int code = event.getScanCode() != 0 ? event.getScanCode() : -event.getKeyCode();
        return ((long)event.getDeviceId() << 32) | Integer.toUnsignedLong(code);
    }

    void clear() { held.clear(); }

    private void release(long key, Sink sink) {
        Integer usage = held.remove(key);
        if (usage != null && !held.containsValue(usage)) sink.send(usage, false);
    }

    private void reconcileModifiers(KeyEvent event, Sink sink, boolean hostAltTab) {
        // A host shortcut may consume a modifier's up before delivery. A
        // later event's meta state tells us which held modifiers disappeared.
        Iterator<Map.Entry<Long, Integer>> keys = held.entrySet().iterator();
        Set<Integer> released = null;
        while (keys.hasNext()) {
            Map.Entry<Long, Integer> entry = keys.next();
            if ((int)(entry.getKey() >>> 32) != event.getDeviceId()) continue;
            int usage = entry.getValue();
            boolean missing = switch (usage) {
                case 0xe0, 0xe4 -> !event.isCtrlPressed();
                case 0xe1, 0xe5 -> !event.isShiftPressed();
                case 0xe2, 0xe6 -> hostAltTab || !event.isAltPressed();
                default -> false;
            };
            if (missing) {
                keys.remove();
                if (released == null) released = new HashSet<>();
                released.add(usage);
            }
        }
        if (released != null) for (int usage : released)
            if (!held.containsValue(usage)) sink.send(usage, false);
    }

    Route route(KeyEvent event, boolean capturing, Sink sink, Runnable releaseCapture) {
        int action = event.getAction();
        if (action != KeyEvent.ACTION_DOWN && action != KeyEvent.ACTION_UP) return Route.FLUTTER;
        boolean down = action == KeyEvent.ACTION_DOWN;
        long key = identity(event);
        if (!down && consumed.remove(key)) {
            release(key, sink);
            return Route.CAPTURED;
        }
        if (down && event.getRepeatCount() == 0) {
            // An up can be lost while another window has focus. A fresh down
            // starts a new ownership interval rather than inheriting it.
            consumed.remove(key);
            hostChords.remove(key);
            release(key, sink);
        }
        if (hostChords.contains(key)) {
            if (!down) hostChords.remove(key);
            return Route.ANDROID;
        }
        if (!capturing) return down && consumed.contains(key) ? Route.CAPTURED : Route.FLUTTER;
        int code = event.getKeyCode();
        boolean hostAltTab = code == KeyEvent.KEYCODE_TAB && event.isAltPressed();
        reconcileModifiers(event, sink, hostAltTab);
        if (event.isMetaPressed() ||
                code == KeyEvent.KEYCODE_META_LEFT || code == KeyEvent.KEYCODE_META_RIGHT ||
                hostAltTab) {
            // Flutter has never seen the captured modifiers. Sending these
            // chords into Flutter could trigger its Tab/focus shortcuts.
            if (down) {
                hostChords.add(key);
                consumed.remove(key);
                release(key, sink);
            }
            return Route.ANDROID;
        }
        if (event.isSystem() || !down) return Route.FLUTTER;
        if (code == KeyEvent.KEYCODE_G && event.isCtrlPressed() && event.isAltPressed()) {
            consumed.add(key);
            releaseCapture.run();
            return Route.CAPTURED;
        }
        int usage = usage(event);
        if (usage == 0) return Route.FLUTTER;
        if (event.getRepeatCount() == 0) {
            consumed.add(key);
            if (!event.isCanceled()) {
                boolean existing = held.containsValue(usage);
                held.put(key, usage);
                if (!existing) sink.send(usage, true);
            }
        }
        return Route.CAPTURED;
    }
}
