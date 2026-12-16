package de.esolutions.fw.comm.asi.navigation.esoposproviderfull.impl;
import de.esolutions.fw.comm.asi.navigation.esoposproviderfull.*;
/** Test only. Never packaged. */
public class EsoPosProviderFullProxy {
    public static class Lifecycle {
        public int errorCode;
        public int getErrorCode() { return errorCode; }
    }
    public static EsoPosProviderFullProxy latest;
    public static boolean autoUpdateState = true;
    public static boolean connectShouldFail;
    public boolean alive, error, closed, subscribed, configured;
    public Lifecycle lifecycle = new Lifecycle();
    public EsoPosProviderFullReply listener;
    public EsoPosProviderFullProxy(int id, EsoPosProviderFullReply l) {
        if (id != 0) throw new AssertionError();
        listener = l;
        latest = this;
    }
    public EsoPosProviderFullProxy getProxy() { return this; }
    public Lifecycle getLifecycle() { return lifecycle; }
    public boolean connectAsync() { return !connectShouldFail; }
    public boolean disconnectAsync() { closed = true; return true; }
    public boolean isAlive() { return alive; }
    public boolean isError() { return error; }
    public void setConfig(sConfig c) { configured = c != null; }
    public void setNotification() { subscribed = true; }
    public void setActive(boolean active) {
        if (!active || !configured || !subscribed) throw new AssertionError();
        if (autoUpdateState) listener.updateState(2);
    }
}
