// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
package vwvc;

import java.util.Vector;
import org.dsi.ifc.caraircondition.DSICarAirConditionListener;
import org.dsi.ifc.carlight.DSICarLightListener;
import org.dsi.ifc.carseat.DSICarSeatListener;
import org.dsi.ifc.cardrivingcharacteristics.DSICarDrivingCharacteristicsListener;
import org.dsi.ifc.careco.DSICarEcoListener;
import org.dsi.ifc.carkombi.DSICarKombiListener;
import org.dsi.ifc.audio.DSISoundListener;
import org.dsi.ifc.carcomfort.DSICarComfortListener;
import org.dsi.ifc.carparkingsystem.DSICarParkingSystemListener;
import org.dsi.ifc.global.CarViewOption;

/**
 * 仅供离线单测使用的 Mock VW DSI 环境辅助类（不打进实车 JAR）。
 */
public final class MockDsiEnv {
    public static org.dsi.ifc.carcomfort.RDKTireDisplayData readTires;
    public static org.dsi.ifc.carvehiclestates.OilLevelData readOil;
    public static int readValidity = 1, readCount, clearCount;
    public static boolean readOpen, readClose, failClear;
    public static boolean readOnlyPdcClose, readOnlyVpsClose, readVpsInvalidPdcClose;
    public static org.dsi.ifc.base.DSIListener lateListener;
    public static boolean readback(org.dsi.ifc.base.DSIListener l, int[] attrs) {
        if (!"vwvc.Readback".equals(l.toString())) return false;
        readCount++;
        lateListener = l;
        if (l instanceof org.dsi.ifc.carparkingsystem.DSICarParkingSystemListener) {
            if (attrs.length != 2) throw new AssertionError("parking attrs");
            org.dsi.ifc.carparkingsystem.DSICarParkingSystemListener pl = (org.dsi.ifc.carparkingsystem.DSICarParkingSystemListener)l;
            if (readVpsInvalidPdcClose) {
                pl.updateVPSVideoInfo(new org.dsi.ifc.carparkingsystem.VPSVideoInfo(false), 2);
                pl.updatePDCInfo(new org.dsi.ifc.carparkingsystem.PDCInfo(false), 1);
            } else if (readOnlyPdcClose) {
                pl.updatePDCInfo(new org.dsi.ifc.carparkingsystem.PDCInfo(false), readValidity);
            } else if (readOnlyVpsClose) {
                pl.updateVPSVideoInfo(new org.dsi.ifc.carparkingsystem.VPSVideoInfo(false), readValidity);
            } else {
                if (readClose) pl.updatePDCInfo(new org.dsi.ifc.carparkingsystem.PDCInfo(false), readValidity);
                if (readOpen || readClose) pl.updateVPSVideoInfo(new org.dsi.ifc.carparkingsystem.VPSVideoInfo(readOpen), readValidity);
            }
        } else if (attrs.length != 1) throw new AssertionError("unexpected extra subscription");
        else if (l instanceof org.dsi.ifc.carvehiclestates.DSICarVehicleStatesListener) {
            if (readOil != null) ((org.dsi.ifc.carvehiclestates.DSICarVehicleStatesListener)l).updateOilLevelData(readOil,readValidity);
        } else if (readTires != null) {
            if (l instanceof org.dsi.ifc.carcomfort.DSICarComfortListener)
                ((org.dsi.ifc.carcomfort.DSICarComfortListener)l).updateRDKTireDisplay(readTires, readValidity);
            else ((de.vw.mib.dsi.carcomfort.DSICarComfortListener)l).updateRDKTireDisplay(readTires,readValidity);
        }
        return true;
    }
    public static boolean clearReadback(org.dsi.ifc.base.DSIListener l) {
        if (!"vwvc.Readback".equals(l.toString())) return false;
        clearCount++;
        if (failClear) throw new IllegalStateException();
        return true;
    }
    public static final Vector calls = new Vector();
    public static DSICarAirConditionListener listener = null;
    public static DSICarLightListener lightListener = null;
    public static DSICarSeatListener seatListener = null;
    public static DSICarDrivingCharacteristicsListener driveListener = null;
    public static DSICarEcoListener ecoListener = null;
    public static DSICarKombiListener kombiListener = null;
    public static DSISoundListener soundListener = null;
    public static DSICarComfortListener comfortListener = null;
    public static DSICarParkingSystemListener parkingListener = null;

    // /probe_all_vo 临时订阅与释放计数（验证平时零开销 & 采完自动 clearNotification）
    public static int comfortSetCount = 0, comfortClearCount = 0;
    public static int parkingSetCount = 0, parkingClearCount = 0;
    public static int daSetCount = 0, daClearCount = 0;
    public static int wlcSetCount = 0, wlcClearCount = 0;
    public static int vsSetCount = 0, vsClearCount = 0;
    public static int pmSetCount = 0, pmClearCount = 0;
    public static boolean vsSubscribedHighFreq = false;

    public static void pushExtViewOptions(
            int ambientSt, int drvMsgSt, int psgMsgSt, int driveModeSt,
            int airSuspSt, int startStopSt, int hudSt, int hudSnowSt,
            int soundMask, int bootSt) {
        if (lightListener != null) {
            org.dsi.ifc.carlight.IntLightViewOptions vo = new org.dsi.ifc.carlight.IntLightViewOptions();
            vo.intLightState = new CarViewOption(0);
            vo.intLightAmbientLightColor = new CarViewOption(ambientSt);
            vo.intLightActiveProfile = new CarViewOption(ambientSt);
            vo.intLightBrightness = new CarViewOption(ambientSt);
            vo.intLightColour = new CarViewOption(0);
            vo.intLightContourLightColor = new CarViewOption(0);
            vo.intLightIlluminationProfile1 = new CarViewOption(ambientSt);
            vo.intLightIlluminationProfile8 = new CarViewOption(ambientSt);
            vo.intLightRGBColorList = new CarViewOption(ambientSt);
            lightListener.updateIntLightViewOptions(vo, 1);
        }
        if (seatListener != null) {
            org.dsi.ifc.carseat.SeatViewOptions vo = new org.dsi.ifc.carseat.SeatViewOptions();
            vo.seatSettings1RL = new org.dsi.ifc.carseat.SeatZoneViewOptions();
            vo.seatSettings1RL.seatMassage = new CarViewOption(drvMsgSt);
            vo.seatSettings1RL.seatPremiumMassage = new CarViewOption(0);
            vo.seatSettings1RL.seatMassageSwitcher = new CarViewOption(drvMsgSt);
            vo.seatSettings1RR = new org.dsi.ifc.carseat.SeatZoneViewOptions();
            vo.seatSettings1RR.seatMassage = new CarViewOption(psgMsgSt);
            vo.seatSettings1RR.seatPremiumMassage = new CarViewOption(0);
            vo.seatSettings1RR.seatMassageSwitcher = new CarViewOption(psgMsgSt);
            seatListener.updateSeatViewOptions(vo, 1);
        }
        if (driveListener != null) {
            org.dsi.ifc.cardrivingcharacteristics.CharismaViewOptions cvo = new org.dsi.ifc.cardrivingcharacteristics.CharismaViewOptions();
            cvo.activeProfile = new CarViewOption(driveModeSt);
            cvo.profileDynamic = new CarViewOption(driveModeSt);
            cvo.profileOffroadAllroad = new CarViewOption(driveModeSt);
            driveListener.updateCharismaViewOptions(cvo, 1);

            org.dsi.ifc.cardrivingcharacteristics.SuspensionControlViewOptions svo = new org.dsi.ifc.cardrivingcharacteristics.SuspensionControlViewOptions();
            svo.liftMode = new CarViewOption(airSuspSt);
            svo.activeProfile = new CarViewOption(airSuspSt);
            svo.airsuspActiveMode = new CarViewOption(airSuspSt);
            driveListener.updateSuspensionControlViewOptions(svo, 1);
        }
        if (ecoListener != null) {
            org.dsi.ifc.careco.EAViewOptions evo = new org.dsi.ifc.careco.EAViewOptions();
            evo.startStop = new CarViewOption(startStopSt);
            ecoListener.updateEAViewOptions(evo, 1);
            org.dsi.ifc.careco.StartStopViewOptions ssvo = new org.dsi.ifc.careco.StartStopViewOptions();
            ssvo.state = new CarViewOption(startStopSt);
            ecoListener.updateStartStopViewOptions(ssvo, 1);
        }
        if (kombiListener != null) {
            org.dsi.ifc.carkombi.HUDViewOptions hvo = new org.dsi.ifc.carkombi.HUDViewOptions();
            hvo.systemOnOff = new CarViewOption(hudSt);
            hvo.brightness = new CarViewOption(hudSt);
            hvo.heightAdjustment = new CarViewOption(hudSt);
            hvo.colour = new CarViewOption(hudSnowSt);
            kombiListener.updateHUDViewOptions(hvo, 1);
        }
        if (soundListener != null) {
            soundListener.updatePresetEQList(soundMask, 1);
            soundListener.updatePresetPositionList(soundMask, 1);
        }
        if (comfortListener != null) {
            org.dsi.ifc.carcomfort.DoorLockingViewOptions dvo = new org.dsi.ifc.carcomfort.DoorLockingViewOptions();
            dvo.clBootOpen = new CarViewOption(bootSt);
            dvo.bootOpen = new CarViewOption(2);
            comfortListener.updateDoorLockingViewOptions(dvo, 1);
        }
    }

    public static void clearCalls() { calls.removeAllElements(); }
    public static int callCount() { return calls.size(); }

    public static void record(String desc) {
        calls.addElement(desc);
    }

    public static void pushTouaregCn2ZoneViewOptions() {
        if (listener == null) return;
        org.dsi.ifc.caraircondition.AirconMasterViewOptions m = new org.dsi.ifc.caraircondition.AirconMasterViewOptions();
        m.airconEcoAC = new org.dsi.ifc.caraircondition.CarViewOption(2);
        m.airconPureAirExtended = new org.dsi.ifc.caraircondition.CarViewOption(2);
        m.airconSteeringWheelHeaterViewOptions = new org.dsi.ifc.caraircondition.AirconSteeringWheelHeaterViewOptions();
        m.configuration = new org.dsi.ifc.caraircondition.AirconMasterConfiguration(2, false, false);
        listener.updateAirconViewOptionsMaster(m, 1);

        org.dsi.ifc.caraircondition.AirconRowViewOptions r1 = new org.dsi.ifc.caraircondition.AirconRowViewOptions();
        r1.zoneLeftViewOptions = new org.dsi.ifc.caraircondition.AirconZoneViewOptions(2, 2, 2);
        r1.zoneRightViewOptions = new org.dsi.ifc.caraircondition.AirconZoneViewOptions(2, 2, 2);
        r1.configuration = new org.dsi.ifc.caraircondition.AirconRowConfiguration(7, 12);
        listener.updateAirconViewOptionsRow1(r1, 1);

        org.dsi.ifc.caraircondition.AirconPureAirSetup pa = new org.dsi.ifc.caraircondition.AirconPureAirSetup();
        pa.systemOnOff = false;
        org.dsi.ifc.caraircondition.AirconPureAirMessages msgs = new org.dsi.ifc.caraircondition.AirconPureAirMessages(false, false, false);
        listener.updateAirconPureAirExtended(pa, 0, msgs, 1);
    }

    public static void pushLowSpecNoVentViewOptions() {
        if (listener == null) return;
        org.dsi.ifc.caraircondition.AirconRowViewOptions r1 = new org.dsi.ifc.caraircondition.AirconRowViewOptions();
        r1.zoneLeftViewOptions = new org.dsi.ifc.caraircondition.AirconZoneViewOptions(2, 0, 2);
        r1.zoneRightViewOptions = new org.dsi.ifc.caraircondition.AirconZoneViewOptions(2, 0, 2);
        r1.configuration = new org.dsi.ifc.caraircondition.AirconRowConfiguration(7, 12);
        listener.updateAirconViewOptionsRow1(r1, 1);
    }

    public static void pushHighSpec4ZoneSwhViewOptions() {
        if (listener == null) return;
        org.dsi.ifc.caraircondition.AirconMasterViewOptions m = new org.dsi.ifc.caraircondition.AirconMasterViewOptions();
        m.airconEcoAC = new org.dsi.ifc.caraircondition.CarViewOption(2);
        m.airconPureAirExtended = new org.dsi.ifc.caraircondition.CarViewOption(2);
        m.airconSteeringWheelHeaterViewOptions = new org.dsi.ifc.caraircondition.AirconSteeringWheelHeaterViewOptions();
        m.airconSteeringWheelHeaterViewOptions.heating = new org.dsi.ifc.caraircondition.CarViewOption(2);
        m.configuration = new org.dsi.ifc.caraircondition.AirconMasterConfiguration(4, true, true);
        listener.updateAirconViewOptionsMaster(m, 1);

        org.dsi.ifc.caraircondition.AirconSteeringWheelHeater swh = new org.dsi.ifc.caraircondition.AirconSteeringWheelHeater();
        swh.heating = false;
        swh.heatingStep = 0;
        listener.updateAirconSteeringWheelHeater(swh, 1);
    }

    public static void pushInitialState(boolean hvacOn, int drvRaw, int psgRaw, int fan, int drvHeat, int psgHeat) {
        if (listener == null) return;
        listener.updateAirconSystemOnOffRow1(hvacOn, 1);
        listener.updateAirconTempZone1(new org.dsi.ifc.caraircondition.AirconTemp(drvRaw, 0), 1);
        listener.updateAirconTempZone2(new org.dsi.ifc.caraircondition.AirconTemp(psgRaw, 0), 1);
        listener.updateAirconAirVolumeZone1(new org.dsi.ifc.caraircondition.AirconAirVolume(fan, 0, 0), 1);
        listener.updateAirconSeatHeaterZone1(drvHeat > 0 ? 1 : 0, drvHeat * 2, 1);
        listener.updateAirconSeatHeaterZone2(psgHeat > 0 ? 1 : 0, psgHeat * 2, 1);
    }
}
