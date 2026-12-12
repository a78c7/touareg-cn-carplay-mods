package org.dsi.ifc.caraircondition;
public final class AirconZoneViewOptions {
    public CarViewOption airconSeatHeater;
    public CarViewOption airconSeatVentilation;
    public CarViewOption airconAirDistribution;
    public AirconZoneViewOptions(int h, int v, int d) {
        this.airconSeatHeater = new CarViewOption(h);
        this.airconSeatVentilation = new CarViewOption(v);
        this.airconAirDistribution = new CarViewOption(d);
    }
}
