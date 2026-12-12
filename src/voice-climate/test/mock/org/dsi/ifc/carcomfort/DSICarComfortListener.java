package org.dsi.ifc.carcomfort;
import org.dsi.ifc.base.DSIListener;
public interface DSICarComfortListener extends DSIListener {
    void updateDoorLockingViewOptions(DoorLockingViewOptions vo, int flag);
    void updateDoorLockingBootOpen(boolean open, int flag);
    void updateDoorLockingLockStatus(DoorLockingLockStatus st, int flag);
    void updateDoorLockingWindowStatus(DoorLockingWindowStatus st, int flag);
    void updateMirrorViewOptions(MirrorViewOptions vo, int flag);
    void updateMirrorFolding(boolean folded, int flag);
    void updateSunroofFrontViewOptions(SunroofViewOptions vo, int flag);
    void updateSunroofFrontSunroofState(SunroofSunroofState st, int flag);
    void updateSunroofFrontBlindState(SunroofBlindState st, int flag);
    void updateWiperViewOptions(WiperViewOptions vo, int flag);
    void updateBrakeViewOptions(BrakeViewOptions vo, int flag);
    void updateRDKViewOptions(RDKViewOptions vo, int flag);
    void updateRDKTireDisplay(RDKTireDisplayData d, int flag);
}
