package org.dsi.ifc.careco;
import org.dsi.ifc.base.DSIListener;
public interface DSICarEco {
    int ATTR_STARTSTOPVIEWOPTIONS = 12;
    int ATTR_EAVIEWOPTIONS = 42;
    int ATTR_EASTARTSTOP = 1;
    int ATTR_STARTSTOPSTATE = 2;
    void setNotification(int[] attrs, DSIListener l);
    void clearNotification(int[] attrs, DSIListener l);
    void setEAStartStop(boolean on);
}
