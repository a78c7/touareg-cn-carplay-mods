package org.dsi.ifc.carparkingsystem;
import org.dsi.ifc.base.DSIListener;
public interface DSICarParkingSystemListener extends DSIListener {
    void updateParkingSystemViewOptions(ParkingSystemViewOptions vo, int flag);
    void updatePDCSystemOnOff(boolean on, int flag);
    void updatePDCMute(boolean mute, int flag);
    void updatePDCInfo(PDCInfo info, int flag);
    void updateVPSSystemOnOff(boolean on, int flag);
    void updateVPSVideoInfo(VPSVideoInfo info, int flag);
    void updateVPSSystemState(boolean on, int flag);
    void updateVPSCameraStates(VPSCameraStates st, int flag);
}
