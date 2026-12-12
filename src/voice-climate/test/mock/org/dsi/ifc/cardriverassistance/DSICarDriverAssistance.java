package org.dsi.ifc.cardriverassistance;
import org.dsi.ifc.base.DSIListener;
public interface DSICarDriverAssistance {
    int ATTR_SWAVIEWOPTIONS = 1;
    int ATTR_NVVIEWOPTIONS = 8;
    int ATTR_NVACTIVATION = 9;
    int ATTR_LDWHCAVIEWOPTIONS = 19;
    int ATTR_LDWHCASYSTEMONOFF = 57;
    int ATTR_ACCVIEWOPTIONS = 24;
    void setNotification(int[] attrs, DSIListener l);
    void clearNotification(int[] attrs, DSIListener l);
}
