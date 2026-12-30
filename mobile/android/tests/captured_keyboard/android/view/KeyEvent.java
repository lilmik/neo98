// SPDX-License-Identifier: GPL-2.0-or-later
package android.view;

/** Minimal host-side fixture for the KeyEvent methods used by CapturedKeyboard. */
public final class KeyEvent {
    public static final int ACTION_DOWN = 0, ACTION_UP = 1, ACTION_MULTIPLE = 2;
    public static final int KEYCODE_TAB = 61, KEYCODE_G = 35;
    public static final int KEYCODE_META_LEFT = 117, KEYCODE_META_RIGHT = 118;
    public static final int META_SHIFT_ON = 1, META_ALT_ON = 2;
    public static final int META_CTRL_ON = 0x1000, META_META_ON = 0x10000;

    private final int action, keyCode, scanCode, deviceId, repeat, meta;
    private final boolean system, canceled;

    public KeyEvent(int action, int keyCode, int scanCode, int deviceId,
            int repeat, int meta, boolean system, boolean canceled) {
        this.action = action;
        this.keyCode = keyCode;
        this.scanCode = scanCode;
        this.deviceId = deviceId;
        this.repeat = repeat;
        this.meta = meta;
        this.system = system;
        this.canceled = canceled;
    }

    public int getAction() { return action; }
    public int getKeyCode() { return keyCode; }
    public int getScanCode() { return scanCode; }
    public int getDeviceId() { return deviceId; }
    public int getRepeatCount() { return repeat; }
    public boolean isCtrlPressed() { return (meta & META_CTRL_ON) != 0; }
    public boolean isShiftPressed() { return (meta & META_SHIFT_ON) != 0; }
    public boolean isAltPressed() { return (meta & META_ALT_ON) != 0; }
    public boolean isMetaPressed() { return (meta & META_META_ON) != 0; }
    public boolean isSystem() { return system; }
    public boolean isCanceled() { return canceled; }
}
