package de.vw.mib.asl.api.system;

public interface KeyListener {
    void onPressed(int keyId);
    void onReleased(int keyId);
    void onLongPressed(int keyId);
    void onLongReleased(int keyId);
    void onUltraLongPressed(int keyId);
    void onMultiPressed(int keyId);
}
