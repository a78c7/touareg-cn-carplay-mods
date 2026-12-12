package org.dsi.ifc.base;

public interface DSIListener {
    void asyncException(int errorCode, String errorMsg, int requestType);
}
