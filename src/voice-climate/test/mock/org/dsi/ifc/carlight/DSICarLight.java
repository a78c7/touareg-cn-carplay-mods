package org.dsi.ifc.carlight;
import org.dsi.ifc.base.DSIListener;
import org.dsi.ifc.global.CarArrayListUpdateInfo;
public interface DSICarLight {
    int ATTR_INTLIGHTVIEWOPTIONS = 100;
    int ATTR_INTLIGHTACTIVEPROFILE = 1;
    int ATTR_INTLIGHTAMBIENTLIGHTCOLOR = 2;
    int ATTR_INTLIGHTCONTOURLIGHTCOLOR = 3;
    int ATTR_INTLIGHTBRIGHTNESS = 4;
    int ATTR_INTLIGHTCOLOUR = 5;
    int ATTR_INTLIGHTSTATE = 6;
    int ATTR_INTLIGHTILLUMINATIONPROFILE1 = 7;
    int ATTR_INTLIGHTILLUMINATIONPROFILE8 = 8;
    int ATTR_INTLIGHTRGBCOLORLISTTOTALNUMBEROFELEMENTS = 9;
    int ATTR_INTLIGHTRGBCOLORLISTUPDATEINFO = 10;
    void setNotification(int[] attrs, DSIListener l);
    void clearNotification(int[] attrs, DSIListener l);
    void setIntLightActiveProfile(int profile);
    void setIntLightIlluminationProfile(int profile, int value);
    void setIntLightAmbientLightColor(IntLightRGBValues rgb);
    void setIntLightContourLightColor(IntLightRGBValues rgb);
    void setIntLightBrightness(IntLightBrightness br);
    void setIntLightState(int s);
    void requestIntLightRGBColorList(CarArrayListUpdateInfo info);
}
