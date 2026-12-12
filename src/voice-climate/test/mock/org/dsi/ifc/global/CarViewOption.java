package org.dsi.ifc.global;
public final class CarViewOption {
    public int state;
    public int reason;
    public CarViewOption(int s) { this.state = s; this.reason = 0; }
    public CarViewOption(int s, int r) { this.state = s; this.reason = r; }
}
