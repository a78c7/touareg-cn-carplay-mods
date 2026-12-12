package org.dsi.ifc.powermanagement;
import org.dsi.ifc.base.DSIListener;
public interface DSIPowerManagement {
    int ATTR_CLAMPSIGNAL = 4;
    int ATTR_CARLOCKED = 14;
    int ATTR_DRIVERDOOROPENED = 15;
    void setNotification(int[] attrs, DSIListener l);
    void clearNotification(int[] attrs, DSIListener l);
}
