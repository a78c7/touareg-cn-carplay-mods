package org.dsi.ifc.carvehiclestates;
import org.dsi.ifc.base.DSIListener;
import org.dsi.ifc.global.CarViewOption;
import vwvc.MockDsiEnv;

public final class MockCarVehicleStatesService implements DSICarVehicleStates {
    public void setNotification(int[] attrs, DSIListener l) {
        if (MockDsiEnv.readback(l, attrs)) return;
        MockDsiEnv.vsSetCount++;
        if (attrs != null && attrs.length == 1 && attrs[0] == ATTR_OILLEVELDATA) return;
        // 验证探针绝对不能订阅高频属性 ATTR_DYNAMICVEHICLEINFOHIGHFREQUENT(14)
        if (attrs != null) {
            for (int i = 0; i < attrs.length; i++) {
                if (attrs[i] == ATTR_DYNAMICVEHICLEINFOHIGHFREQUENT) {
                    MockDsiEnv.vsSubscribedHighFreq = true;
                }
            }
        }
        if (l instanceof DSICarVehicleStatesListener) {
            DSICarVehicleStatesListener vl = (DSICarVehicleStatesListener) l;
            vl.updateOilLevelViewOption(new CarViewOption(2, 0), 1);
            OilLevelData old = new OilLevelData();
            old.level = 85;
            old.oilsystem = true;
            old.bargraph = true;
            vl.updateOilLevelData(old, 1);

            vl.updateVINViewOption(new CarViewOption(2, 0), 1);
            vl.updateVINData("WVG\"TEST\nVIN001", 1);

            DynamicVehicleInfoMidFrequent mf = new DynamicVehicleInfoMidFrequent();
            mf.batteryVoltage = 12.6f;
            mf.doorStateDriver = false;
            mf.doorStateCoDriver = false;
            mf.doorStateRearDriver = false;
            mf.doorStateRearCoDriver = false;
            mf.lowBeamHeadlightIsActive = true;
            mf.quattroSportTemperatureOil = Float.NaN;
            mf.selfCycleRef = mf;
            vl.updateDynamicVehicleInfoMidFrequent(mf, 1);

            SemiStaticVehicleData ssv = new SemiStaticVehicleData();
            ssv.maxOutputPower = 250;
            ssv.maxTorque = 450;
            ssv.engineDisplacement = 3.0f;
            vl.updateSemiStaticVehicleData(ssv, 1);
        }
    }

    public void clearNotification(int[] attrs, DSIListener l) {
        if (MockDsiEnv.clearReadback(l)) return;
        MockDsiEnv.vsClearCount++;
    }
}
