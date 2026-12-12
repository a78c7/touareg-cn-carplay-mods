package org.dsi.ifc.caraircondition;

import org.dsi.ifc.base.DSIListener;

public interface DSICarAirConditionListener extends DSIListener {
    void updateAirconViewOptionsMaster(AirconMasterViewOptions v, int flag);
    void updateAirconViewOptionsRow1(AirconRowViewOptions v, int flag);
    void updateAirconSystemOnOffRow1(boolean on, int flag);
    void updateAirconTempZone1(AirconTemp t, int flag);
    void updateAirconTempZone2(AirconTemp t, int flag);
    void updateAirconAirVolumeZone1(AirconAirVolume v, int flag);
    void updateAirconSeatHeaterZone1(int st, int val, int flag);
    void updateAirconSeatHeaterZone2(int st, int val, int flag);
    void updateAirconPureAirExtended(AirconPureAirSetup p, int flag);
    void updateAirconPureAirExtended(AirconPureAirSetup p, int progress, AirconPureAirMessages msgs, int flag);
    void updateAirconSteeringWheelHeater(AirconSteeringWheelHeater h, int flag);
}
