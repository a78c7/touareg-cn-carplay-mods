package org.dsi.ifc.carcomfort;
import org.dsi.ifc.base.DSIListener;
import org.dsi.ifc.global.CarViewOption;
import vwvc.MockDsiEnv;

public final class MockCarComfortService implements DSICarComfort {
    public void setNotification(int[] attrs, DSIListener l) {
        if (MockDsiEnv.readback(l, attrs)) return;
        MockDsiEnv.comfortSetCount++;
        MockDsiEnv.comfortListener = (DSICarComfortListener) l;
        if (attrs != null && l instanceof DSICarComfortListener) {
            for (int i = 0; i < attrs.length; i++) {
                if (attrs[i] == ATTR_MIRRORVIEWOPTIONS) {
                    pushExtendedComfortState((DSICarComfortListener) l);
                    break;
                }
            }
        }
    }

    public void clearNotification(int[] attrs, DSIListener l) {
        if (MockDsiEnv.clearReadback(l)) return;
        MockDsiEnv.comfortClearCount++;
    }

    public void setDoorLockingClBootOpen(boolean open) {
        MockDsiEnv.record("clBootOpen(" + open + ")");
    }

    public void setDoorLockingBootOpen(boolean open) {
        MockDsiEnv.record("easyOpenSetting(" + open + ")");
    }

    private static void pushExtendedComfortState(DSICarComfortListener l) {
        DoorLockingViewOptions dvo = new DoorLockingViewOptions();
        dvo.clBootOpen = new CarViewOption(2, 0);
        dvo.bootOpen = new CarViewOption(2, 0);
        dvo.bootClose = new CarViewOption(2, 0);
        dvo.lockStatus = new CarViewOption(2, 0);
        dvo.windowStatus = new CarViewOption(2, 0);
        dvo.rearBlind = new CarViewOption(0, 8);
        dvo.configuration = new DoorLockingConfiguration();
        dvo.configuration.numberOfDoors = 4;
        dvo.configuration.numberOfWindows = 4;
        dvo.configuration.sunRoof = true;
        dvo.configuration.kessy = true;
        l.updateDoorLockingViewOptions(dvo, 1);

        MirrorViewOptions mvo = new MirrorViewOptions();
        mvo.mirrorFolding = new CarViewOption(2, 0);
        mvo.mirrorControlFoldMirrorOut = new CarViewOption(1, 3);
        mvo.mirrorHeating = new CarViewOption(2, 0);
        mvo.mirrorLowering = new CarViewOption(2, 0);
        l.updateMirrorViewOptions(mvo, 1);
        l.updateMirrorFolding(false, 1);

        SunroofViewOptions svo = new SunroofViewOptions();
        svo.sunroofSliding = new CarViewOption(2, 0);
        svo.sunroofTilting = new CarViewOption(2, 0);
        svo.sunroofBlind = new CarViewOption(2, 0);
        svo.configuration = new SunroofConfiguration();
        svo.configuration.sunroofType = 2;
        svo.configuration.sunroofRearInstallation = false;
        l.updateSunroofFrontViewOptions(svo, 1);

        SunroofSunroofState sss = new SunroofSunroofState();
        sss.sunroofInSlide = true;
        sss.position = 25;
        sss.motionState = 0;
        l.updateSunroofFrontSunroofState(sss, 1);

        SunroofBlindState sbs = new SunroofBlindState();
        sbs.position = 100;
        sbs.motionState = 0;
        l.updateSunroofFrontBlindState(sbs, 1);

        WiperViewOptions wvo = new WiperViewOptions();
        wvo.wiperServicePosition = new CarViewOption(2, 0);
        wvo.wiperRainSensorOnOff = new CarViewOption(2, 0);
        l.updateWiperViewOptions(wvo, 1);

        BrakeViewOptions bvo = new BrakeViewOptions();
        bvo.brakeAutoHold = new CarViewOption(2, 0);
        bvo.brakeEscMode = new CarViewOption(2, 0);
        bvo.brakeHdcMode = new CarViewOption(0, 4);
        l.updateBrakeViewOptions(bvo, 1);

        DoorLockingLockStatus ls = new DoorLockingLockStatus();
        ls.vehicleLockState = 1;
        ls.driverDoor = 0;
        ls.codriverDoor = 0;
        ls.fondDoorLeft = 0;
        ls.fondDoorRight = 0;
        ls.hood = 0;
        ls.bootlid = 0;
        ls.vehicleSafe = false;
        l.updateDoorLockingLockStatus(ls, 1);

        DoorLockingWindowStatus ws = new DoorLockingWindowStatus();
        ws.windowDriver = 0;
        ws.windowCodriver = 0;
        ws.windowFondLeft = 0;
        ws.windowFondRight = 0;
        ws.sunRoof = 1;
        l.updateDoorLockingWindowStatus(ws, 1);

        RDKViewOptions rvo = new RDKViewOptions();
        rvo.tireDisplay = new CarViewOption(2, 0);
        rvo.systemOnOff = new CarViewOption(2, 0);
        l.updateRDKViewOptions(rvo, 1);

        RDKTireDisplayData rtd = new RDKTireDisplayData();
        rtd.wheelPressures = new RDKWheelPressures();
        rtd.wheelPressures.pressureUnit = 0;
        rtd.wheelPressures.frontLeft = 25;
        rtd.wheelPressures.frontRight = 25;
        rtd.wheelPressures.rearLeft = 24;
        rtd.wheelPressures.rearRight = 24;
        rtd.wheelTemperatures = new RDKWheelTemperatures();
        rtd.wheelTemperatures.temperatureUnit = 0;
        rtd.wheelTemperatures.frontLeft = 28;
        rtd.wheelTemperatures.frontRight = 28;
        rtd.wheelTemperatures.rearLeft = 27;
        rtd.wheelTemperatures.rearRight = 27;
        l.updateRDKTireDisplay(rtd, 1);
    }
}
