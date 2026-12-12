package de.vw.mib.configuration;

/**
 * 刻意返回包级私有（非 public）实现类，复现原厂 MH2p AsyncServiceFactoryImpl$AsyncServiceImpl
 * 在 IBM J9 下对实现类反射会抛 IllegalAccessException 的真实环境。
 */
public final class MockSkinSetterFactory {
    public static int lastR = -1, lastG = -1, lastB = -1, callCount = 0;

    static final class PrivateAsyncSetterImpl implements SkinInformationAsyncValueSetterService {
        public void setIntLightAmbientLightColor(int r, int g, int b) {
            lastR = r;
            lastG = g;
            lastB = b;
            callCount++;
        }
    }

    public static void reset() {
        lastR = -1; lastG = -1; lastB = -1; callCount = 0;
    }

    public static Object createPrivateImpl() {
        return new PrivateAsyncSetterImpl();
    }
}
