package org.dsi.ifc.caraircondition;
public final class AirconMasterConfiguration {
    public int numberOfZones;
    public boolean zl2r;
    public boolean zr2r;
    public AirconMasterConfiguration(int n, boolean l2, boolean r2) {
        this.numberOfZones = n; this.zl2r = l2; this.zr2r = r2;
    }
}
