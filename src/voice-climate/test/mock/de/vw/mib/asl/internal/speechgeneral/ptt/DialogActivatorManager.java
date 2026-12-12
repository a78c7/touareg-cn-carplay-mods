package de.vw.mib.asl.internal.speechgeneral.ptt;

import de.vw.mib.asl.api.system.KeyListener;

public final class DialogActivatorManager implements KeyListener {
    public int vwPressedCount = 0;
    public int vwReleasedCount = 0;
    public int vwLongPressedCount = 0;

    public void onPressed(int keyId) { vwPressedCount++; }
    public void onReleased(int keyId) { vwReleasedCount++; }
    public void onLongPressed(int keyId) { vwLongPressedCount++; }
    public void onLongReleased(int keyId) {}
    public void onUltraLongPressed(int keyId) {}
    public void onMultiPressed(int keyId) {}
}
