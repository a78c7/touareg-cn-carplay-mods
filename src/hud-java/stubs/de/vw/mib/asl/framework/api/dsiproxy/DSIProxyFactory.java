package de.vw.mib.asl.framework.api.dsiproxy;

public class DSIProxyFactory {
    // Host tests can replace a disconnected service. This stub is never packaged.
    public static DSIProxyAPI testApi;
    public static DSIProxyAPI getDSIProxyAPI() { return testApi; }
}
