package org.dsi.ifc.carvehiclestates;
public final class DynamicVehicleInfoMidFrequent {
    public float batteryVoltage;
    public boolean doorStateDriver;
    public boolean doorStateCoDriver;
    public boolean doorStateRearDriver;
    public boolean doorStateRearCoDriver;
    public boolean lowBeamHeadlightIsActive;
    public float quattroSportTemperatureOil;
    public DynamicVehicleInfoMidFrequent selfCycleRef; // 故意构造循环引用，验证探针防无限递归
}
