package org.dsi.ifc.carlight;
import org.dsi.ifc.base.DSIListener;
import org.dsi.ifc.global.CarArrayListUpdateInfo;
import vwvc.MockDsiEnv;
public final class MockCarLightService implements DSICarLight {
    public void setNotification(int[] attrs, DSIListener l) { MockDsiEnv.lightListener = (DSICarLightListener) l; }
    public void clearNotification(int[] attrs, DSIListener l) {}
    public void setIntLightActiveProfile(int p) { MockDsiEnv.record("lightProfile(" + p + ")"); }
    public void setIntLightIlluminationProfile(int p, int v) { MockDsiEnv.record("lightIllum(" + p + "," + v + ")"); }
    public void setIntLightAmbientLightColor(IntLightRGBValues c) {
        MockDsiEnv.record("lightRgb(" + c.baseColorRed + "," + c.baseColorGreen + "," + c.baseColorBlue + ")");
    }
    public void setIntLightContourLightColor(IntLightRGBValues c) {
        MockDsiEnv.record("lightContour(" + c.baseColorRed + "," + c.baseColorGreen + "," + c.baseColorBlue + ")");
    }
    public void setIntLightBrightness(IntLightBrightness b) {
        MockDsiEnv.record("lightBright(" + b.brightness + "," + b.state + ")");
    }
    public void setIntLightState(int s) { MockDsiEnv.record("lightState(" + s + ")"); }
    public void requestIntLightRGBColorList(CarArrayListUpdateInfo info) {
        MockDsiEnv.record("reqRgbList(" + info.startElement + "," + info.numOfElements + ")");
    }
}
