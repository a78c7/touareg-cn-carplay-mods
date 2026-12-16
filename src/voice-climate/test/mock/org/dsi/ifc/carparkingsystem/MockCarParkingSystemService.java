package org.dsi.ifc.carparkingsystem;
import org.dsi.ifc.base.DSIListener;
import org.dsi.ifc.global.CarViewOption;
import vwvc.MockDsiEnv;

public final class MockCarParkingSystemService implements DSICarParkingSystem {
    public void setNotification(int[] attrs, DSIListener l) {
        if (MockDsiEnv.readback(l, attrs)) return;
        MockDsiEnv.parkingSetCount++;
        if (l instanceof DSICarParkingSystemListener) {
            DSICarParkingSystemListener pl = (DSICarParkingSystemListener) l;
            MockDsiEnv.parkingListener = pl;
            boolean wantVo = false;
            boolean wantVpsInfo = false;
            boolean wantPdcInfo = false;
            if (attrs == null || attrs.length == 0) {
                wantVo = true;
            } else {
                for (int i = 0; i < attrs.length; i++) {
                    if (attrs[i] == ATTR_PARKINGSYSTEMVIEWOPTIONS) wantVo = true;
                    if (attrs[i] == ATTR_VPSVIDEOINFO) wantVpsInfo = true;
                    if (attrs[i] == ATTR_PDCINFO) wantPdcInfo = true;
                }
            }
            if (wantVpsInfo) {
                pl.updateVPSVideoInfo(new VPSVideoInfo(false), 1);
            }
            if (wantPdcInfo) {
                pl.updatePDCInfo(new PDCInfo(false), 1);
            }
            if (wantVo) {
                ParkingSystemViewOptions pvo = new ParkingSystemViewOptions();
                pvo.pdcSystemOnOff = new CarViewOption(2, 0);
                pvo.pdcMute = new CarViewOption(2, 0);
                pvo.vpsSystemOnOff = new CarViewOption(2, 0);
                pvo.vpsCameraCleaning = new CarViewOption(2, 0);
                pvo.pdcPiloPaSystemStatePP = new CarViewOption(0, 8);
                pvo.vpsConfiguration = new VPSConfiguration();
                pvo.vpsConfiguration.birdview3DViewPlains = 4;
                pvo.vpsConfiguration.supportedViews = new VPSSupportedViews();
                pvo.vpsConfiguration.supportedViews.rearview = true;
                pvo.vpsConfiguration.supportedViews.frontview = true;
                pvo.vpsConfiguration.supportedViews.leftsideview = true;
                pvo.vpsConfiguration.supportedViews.rightsideview = true;
                pvo.vpsConfiguration.supportedViews.birdview = true;
                pl.updateParkingSystemViewOptions(pvo, 1);

                pl.updatePDCSystemOnOff(false, 1);
                pl.updatePDCMute(false, 1);
                pl.updateVPSSystemOnOff(false, 1);
                pl.updateVPSSystemState(false, 1);

                VPSCameraStates cs = new VPSCameraStates();
                cs.rearCamera = 1;
                cs.frontCamera = 1;
                cs.leftCamera = 1;
                cs.rightCamera = 1;
                pl.updateVPSCameraStates(cs, 1);
            }
        }
    }

    public void clearNotification(int[] attrs, DSIListener l) {
        if (MockDsiEnv.clearReadback(l)) return;
        MockDsiEnv.parkingClearCount++;
    }
}
