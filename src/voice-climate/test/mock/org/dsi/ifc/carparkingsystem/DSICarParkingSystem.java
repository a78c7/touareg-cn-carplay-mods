package org.dsi.ifc.carparkingsystem;
import org.dsi.ifc.base.DSIListener;
public interface DSICarParkingSystem {
    int ATTR_PARKINGSYSTEMVIEWOPTIONS = 1;
    int ATTR_PDCSYSTEMONOFF = 8;
    int ATTR_PDCMUTE = 7;
    int ATTR_PDCINFO = 19;
    int ATTR_VPSSYSTEMONOFF = 25;
    int ATTR_VPSVIDEOINFO = 36;
    int ATTR_VPSSYSTEMSTATE = 69;
    int ATTR_VPSCAMERASTATES = 70;
    int ATTR_WCVIEWOPTIONS = 103;
    void setNotification(int[] attrs, DSIListener l);
    void clearNotification(int[] attrs, DSIListener l);
}
