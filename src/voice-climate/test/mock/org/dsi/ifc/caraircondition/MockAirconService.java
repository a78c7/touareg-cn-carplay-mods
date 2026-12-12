package org.dsi.ifc.caraircondition;

import org.dsi.ifc.base.DSIListener;
import vwvc.MockDsiEnv;

public final class MockAirconService implements DSICarAirCondition {
    public void setNotification(int[] attrs, DSIListener l) {
        MockDsiEnv.listener = (DSICarAirConditionListener) l;
    }
    public void clearNotification(int[] attrs, DSIListener l) { MockDsiEnv.listener = null; }
    public void setAirconSystemOnOffRow(int row, boolean on) { MockDsiEnv.record("row(" + row + "," + on + ")"); }
    public void setAirconTempZone(int zone, AirconTemp t) { MockDsiEnv.record("temp(" + zone + "," + t.tempValue + ")"); }
    public void setAirconAirVolume(int zone, AirconAirVolume v) { MockDsiEnv.record("fan(" + zone + "," + v.airVolume + ")"); }
    public void setAirconAirDistribution(int zone, AirconAirDistribution d) { MockDsiEnv.record("dist(" + zone + "," + d.up + "," + d.body + "," + d.footwell + "," + d.automode + ")"); }
    public void setAirconSeatHeater(int zone, int state, int raw) { MockDsiEnv.record("seatHeat(" + zone + "," + state + "," + raw + ")"); }
    public void setAirconSeatVentilation(int zone, int state, int raw) { MockDsiEnv.record("seatVent(" + zone + "," + state + "," + raw + ")"); }
    public void setAirconSteeringWheelHeater(AirconSteeringWheelHeater h) { MockDsiEnv.record("swh(" + h.heating + "," + h.heatingStep + ")"); }
    public void setAirconDefrost(boolean on) { MockDsiEnv.record("defrost(" + on + ")"); }
    public void setAirconRearWindowHeater(boolean on) { MockDsiEnv.record("rearDefrost(" + on + ")"); }
    public void setAirconAirCirculationMan(boolean on) { MockDsiEnv.record("recirc(" + on + ")"); }
    public void setAirconAutoMode(int zone, AirconAuto a) { MockDsiEnv.record("auto(" + zone + "," + a.normalAuto + ")"); }
    public void setAirconSynchronisation(AirconSynchronisation s) { MockDsiEnv.record("sync(" + s.master + ")"); }
    public void setAirconAC(boolean on) { MockDsiEnv.record("ac(" + on + ")"); }
    public void setAirconMaxAC(boolean on) { MockDsiEnv.record("maxAc(" + on + ")"); }
    public void setAirconEcoAC(boolean on) { MockDsiEnv.record("ecoAc(" + on + ")"); }
    public void setAirconPureAirExtended(AirconPureAirSetup p) { MockDsiEnv.record("pureAir(" + p.systemOnOff + ")"); }
    public void setAirconPureAir(AirconPureAirSetup p) { MockDsiEnv.record("pureAirBase(" + p.systemOnOff + ")"); }
    public void setAirconClimateStyle(int zone, int style) { MockDsiEnv.record("climateStyle(" + zone + "," + style + ")"); }
}
