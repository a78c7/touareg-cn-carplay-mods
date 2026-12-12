package org.dsi.ifc.caraircondition;

public final class AirconPureAirMessages {
    public boolean carBodyShell = false;
    public boolean windowsOpen = false;
    public boolean doorsOpen = false;
    public boolean roofOpen = false;
    public boolean airCareFogRisk = false;
    public boolean manualMode = false;

    public AirconPureAirMessages() {}

    public AirconPureAirMessages(boolean windowsOpen, boolean doorsOpen, boolean roofOpen) {
        this.windowsOpen = windowsOpen;
        this.doorsOpen = doorsOpen;
        this.roofOpen = roofOpen;
    }
}
