package org.dsi.ifc.carlight;
import org.dsi.ifc.base.DSIListener;
import org.dsi.ifc.global.CarArrayListUpdateInfo;
public interface DSICarLightListener extends DSIListener {
    void updateIntLightViewOptions(IntLightViewOptions vo, int flag);
    void updateIntLightAmbientLightColor(IntLightRGBValues v, int flag);
    void updateIntLightBrightness(IntLightBrightness b, int flag);
    void updateIntLightActiveProfile(int p, int flag);
    void updateIntLightIlluminationProfile1(int v, int flag);
    void updateIntLightState(int s, int flag);
    void updateIntLightRGBColorListTotalNumberOfElements(int total, int flag);
    void responseIntLightRGBColorListRA0(CarArrayListUpdateInfo info, IntLightRGBColorListRA0[] arr);
}
