package org.dsi.ifc.carparkingsystem;

public final class PDCInfo {
    public boolean limitedFunctionality = false;
    public boolean trunkOpen = false;

    public PDCInfo() {}

    public PDCInfo(boolean trunkOpen) {
        this.trunkOpen = trunkOpen;
    }
}
