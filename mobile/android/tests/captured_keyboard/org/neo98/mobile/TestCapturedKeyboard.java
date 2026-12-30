// SPDX-License-Identifier: GPL-2.0-or-later
package org.neo98.mobile;

import android.view.KeyEvent;
import java.util.ArrayList;
import java.util.List;

import static android.view.KeyEvent.*;
import static org.neo98.mobile.CapturedKeyboard.Route.*;

public final class TestCapturedKeyboard {
    private record Edge(int usage, boolean down) {}

    private static final class Scenario {
        final CapturedKeyboard keyboard = new CapturedKeyboard();
        final List<Edge> edges = new ArrayList<>();
        boolean capturing = true;
        int releaseCount;

        void route(CapturedKeyboard.Route expected, KeyEvent event) {
            CapturedKeyboard.Route actual = keyboard.route(event, capturing,
                    (usage, down) -> edges.add(new Edge(usage, down)));
            equal(expected, actual);
        }

        // Activity clears its physical key state and the native host performs
        // a global release when capture is lost.
        void loseFocus() {
            capturing = false;
            keyboard.clear();
            releaseCount++;
        }

        void expectEdges(Edge... expected) {
            equal(List.of(expected), edges);
            edges.clear();
        }
    }

    private static void equal(Object expected, Object actual) {
        if (!expected.equals(actual)) {
            throw new AssertionError("Expected " + expected + ", got " + actual);
        }
    }

    private static KeyEvent key(int action, int code, int scan, int device,
            int repeat, int meta) {
        return new KeyEvent(action, code, scan, device, repeat, meta, false, false);
    }

    private static Edge down(int usage) { return new Edge(usage, true); }
    private static Edge up(int usage) { return new Edge(usage, false); }

    private static void pressRepeatAndRelease() {
        Scenario s = new Scenario();
        s.route(CAPTURED, key(ACTION_DOWN, 29, 30, 1, 0, 0));
        s.route(CAPTURED, key(ACTION_DOWN, 29, 30, 1, 1, 0));
        s.route(CAPTURED, key(ACTION_DOWN, 29, 30, 1, 2, 0));
        s.route(CAPTURED, key(ACTION_UP, 29, 30, 1, 0, 0));
        s.expectEdges(down(4), up(4));
        s.route(FLUTTER, key(ACTION_UP, 29, 30, 1, 0, 0));
        s.expectEdges();
    }

    private static void sameUsageOnTwoDevices() {
        Scenario s = new Scenario();
        s.route(CAPTURED, key(ACTION_DOWN, 29, 30, 1, 0, 0));
        s.route(CAPTURED, key(ACTION_DOWN, 29, 30, 2, 0, 0));
        s.route(CAPTURED, key(ACTION_UP, 29, 30, 1, 0, 0));
        s.expectEdges(down(4));
        s.route(CAPTURED, key(ACTION_UP, 29, 30, 2, 0, 0));
        s.expectEdges(up(4));
    }

    private static void focusLossAndRecapture() {
        Scenario s = new Scenario();
        s.route(CAPTURED, key(ACTION_DOWN, 29, 30, 1, 0, 0));
        s.route(CAPTURED, key(ACTION_DOWN, 30, 48, 1, 0, 0));
        s.expectEdges(down(4), down(5));
        s.loseFocus();
        s.route(CAPTURED, key(ACTION_DOWN, 29, 30, 1, 2, 0));
        s.route(CAPTURED, key(ACTION_UP, 29, 30, 1, 0, 0));
        s.expectEdges();

        // B's earlier up was lost while another window was focused.
        s.capturing = true;
        s.route(CAPTURED, key(ACTION_DOWN, 30, 48, 1, 0, 0));
        s.route(CAPTURED, key(ACTION_UP, 30, 48, 1, 0, 0));
        s.expectEdges(down(5), up(5));

        s.route(CAPTURED, key(ACTION_DOWN, 29, 30, 1, 0, 0));
        s.loseFocus();
        // A new down outside capture belongs to Flutter, as does its up.
        s.route(FLUTTER, key(ACTION_DOWN, 29, 30, 1, 0, 0));
        s.route(FLUTTER, key(ACTION_UP, 29, 30, 1, 0, 0));
        s.expectEdges(down(4));
        equal(2, s.releaseCount);
    }

    private static void sideModifiers(int leftCode, int leftScan, int leftUsage,
            int rightCode, int rightScan, int rightUsage, int meta) {
        Scenario s = new Scenario();
        s.route(CAPTURED, key(ACTION_DOWN, leftCode, leftScan, 1, 0, meta));
        s.route(CAPTURED, key(ACTION_DOWN, rightCode, rightScan, 1, 0, meta));
        s.route(CAPTURED, key(ACTION_UP, leftCode, leftScan, 1, 0, meta));
        s.route(CAPTURED, key(ACTION_UP, rightCode, rightScan, 1, 0, 0));
        s.expectEdges(down(leftUsage), down(rightUsage), up(leftUsage), up(rightUsage));
    }

    private static void androidChordsAndLostUp() {
        Scenario s = new Scenario();
        s.route(CAPTURED, key(ACTION_DOWN, 57, 56, 1, 0, META_ALT_ON));
        s.route(ANDROID, key(ACTION_DOWN, KEYCODE_TAB, 15, 1, 0, META_ALT_ON));
        s.expectEdges(down(0xe2), up(0xe2));
        s.route(ANDROID, key(ACTION_DOWN, KEYCODE_TAB, 15, 1, 1, 0));
        s.loseFocus();
        s.route(ANDROID, key(ACTION_UP, KEYCODE_TAB, 15, 1, 0, 0));
        s.route(CAPTURED, key(ACTION_UP, 57, 56, 1, 0, 0));
        s.expectEdges();

        s.capturing = true;
        s.route(CAPTURED, key(ACTION_DOWN, 114, 97, 1, 0, META_CTRL_ON));
        s.route(ANDROID, key(ACTION_DOWN, KEYCODE_META_LEFT, 125, 1, 0,
                META_CTRL_ON | META_META_ON));
        s.route(ANDROID, key(ACTION_DOWN, 30, 48, 1, 0,
                META_CTRL_ON | META_META_ON));
        // Android consumed the control release. An unrelated event with an
        // empty modifier state releases the last keyboard-owned Ctrl.
        s.route(CAPTURED, key(ACTION_DOWN, 29, 30, 1, 0, 0));
        s.expectEdges(down(0xe4), up(0xe4), down(4));
        s.route(ANDROID, key(ACTION_UP, 30, 48, 1, 0, 0));
        s.route(ANDROID, key(ACTION_UP, KEYCODE_META_LEFT, 125, 1, 0, 0));
        s.route(CAPTURED, key(ACTION_UP, 114, 97, 1, 0, 0));
        s.route(CAPTURED, key(ACTION_UP, 29, 30, 1, 0, 0));
        s.expectEdges(up(4));
    }

    private static void capturedCtrlAltG() {
        Scenario s = new Scenario();
        s.route(CAPTURED, key(ACTION_DOWN, 113, 29, 1, 0, META_CTRL_ON));
        s.route(CAPTURED, key(ACTION_DOWN, 58, 100, 1, 0, META_CTRL_ON | META_ALT_ON));
        s.route(CAPTURED, key(ACTION_DOWN, KEYCODE_G, 34, 1, 0,
                META_CTRL_ON | META_ALT_ON));
        equal(true, s.capturing);
        equal(0, s.releaseCount);
        s.expectEdges(down(0xe0), down(0xe6), down(0x0a));
        s.route(CAPTURED, key(ACTION_DOWN, KEYCODE_G, 34, 1, 1, META_CTRL_ON | META_ALT_ON));
        s.route(CAPTURED, key(ACTION_UP, KEYCODE_G, 34, 1, 0, META_CTRL_ON | META_ALT_ON));
        s.route(CAPTURED, key(ACTION_UP, 113, 29, 1, 0, META_ALT_ON));
        s.route(CAPTURED, key(ACTION_UP, 58, 100, 1, 0, 0));
        s.expectEdges(up(0x0a), up(0xe0), up(0xe6));
    }

    private static void uncapturedAndCanceled() {
        Scenario s = new Scenario();
        s.route(FLUTTER, key(ACTION_MULTIPLE, 29, 30, 1, 0, 0));
        s.route(FLUTTER, key(ACTION_DOWN, 29, 0, 1, 0, 0));
        s.route(FLUTTER, key(ACTION_DOWN, 25, 114, 1, 0, 0));
        s.route(FLUTTER, key(ACTION_DOWN, 0, 183, 1, 0, 0));
        s.route(FLUTTER, new KeyEvent(ACTION_DOWN, 29, 30, 1, 0, 0, true, false));
        s.route(CAPTURED, new KeyEvent(ACTION_DOWN, 29, 30, 1, 0, 0, false, true));
        s.route(CAPTURED, key(ACTION_UP, 29, 30, 1, 0, 0));
        s.expectEdges();
    }

    public static void main(String[] args) {
        pressRepeatAndRelease();
        sameUsageOnTwoDevices();
        focusLossAndRecapture();
        sideModifiers(113, 29, 0xe0, 114, 97, 0xe4, META_CTRL_ON);
        sideModifiers(59, 42, 0xe1, 60, 54, 0xe5, META_SHIFT_ON);
        sideModifiers(57, 56, 0xe2, 58, 100, 0xe6, META_ALT_ON);
        androidChordsAndLostUp();
        capturedCtrlAltG();
        uncapturedAndCanceled();
        System.out.println("CapturedKeyboard: 9 scenarios passed");
    }
}
