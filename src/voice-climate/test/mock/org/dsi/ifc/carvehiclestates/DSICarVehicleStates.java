package org.dsi.ifc.carvehiclestates;
import org.dsi.ifc.base.DSIListener;
public interface DSICarVehicleStates {
    int ATTR_OILLEVELVIEWOPTION = 1;
    int ATTR_OILLEVELDATA = 2;
    int ATTR_VINVIEWOPTION = 3;
    int ATTR_VINDATA = 4;
    int ATTR_DYNAMICVEHICLEINFOHIGHFREQUENT = 14;
    int ATTR_DYNAMICVEHICLEINFOMIDFREQUENT = 15;
    int ATTR_SEMISTATICVEHICLEDATAVIEWOPTIONS = 16;
    int ATTR_SEMISTATICVEHICLEDATA = 17;
    void setNotification(int[] attrs, DSIListener l);
    void clearNotification(int[] attrs, DSIListener l);
}
