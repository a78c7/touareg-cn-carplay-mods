package org.dsi.ifc.carvehiclestates;
import org.dsi.ifc.base.DSIListener;
import org.dsi.ifc.global.CarViewOption;
public interface DSICarVehicleStatesListener extends DSIListener {
    void updateOilLevelViewOption(CarViewOption vo, int flag);
    void updateOilLevelData(OilLevelData d, int flag);
    void updateVINViewOption(CarViewOption vo, int flag);
    void updateVINData(String vin, int flag);
    void updateDynamicVehicleInfoMidFrequent(DynamicVehicleInfoMidFrequent d, int flag);
    void updateSemiStaticVehicleData(SemiStaticVehicleData d, int flag);
}
