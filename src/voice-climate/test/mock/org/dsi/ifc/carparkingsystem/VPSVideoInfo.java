package org.dsi.ifc.carparkingsystem;

public final class VPSVideoInfo {
    public boolean trailerHitched = false;
    public boolean trunkOpen = false;
    public boolean speedToHigh = false;
    public boolean calibration = true;

    public VPSVideoInfo() {}

    public VPSVideoInfo(boolean trunkOpen) {
        this.trunkOpen = trunkOpen;
    }
}
