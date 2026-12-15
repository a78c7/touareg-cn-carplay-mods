package org.dsi.ifc.carkombi;
import org.dsi.ifc.base.DSIListener;
public interface DSICarKombi {
    int ATTR_SIAOILINSPECTION = 3;
    int ATTR_SIASERVICEDATA = 2;
    int ATTR_HUDVIEWOPTIONS = 37;
    int ATTR_HUDSYSTEMONOFF = 80;
    int ATTR_HUDBRIGHTNESS = 39;
    int ATTR_HUDHEIGHTADJUSTMENT = 38;
    int ATTR_HUDCOLOUR = 81;
    int HUDCOLOUR_DEFAULT = 0;
    int HUDCOLOUR_ALTERNATIVE = 1;
    int HUDCOLOURDESIGN_AUTO = 0;
    void setNotification(int[] attrs, DSIListener l);
    void clearNotification(int[] attrs, DSIListener l);
    void setHUDSystemOnOff(boolean on);
    void setHUDBrightness(byte b);
    void setHUDHeightAdjustment(byte h);
    void setHUDColour(int col, int design);
}
