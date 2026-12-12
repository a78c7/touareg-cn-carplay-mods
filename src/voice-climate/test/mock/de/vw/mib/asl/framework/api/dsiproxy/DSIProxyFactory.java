package de.vw.mib.asl.framework.api.dsiproxy;

public final class DSIProxyFactory {
    public static boolean preferMibCarComfort = false;
    public static MockApi getDSIProxyAPI() { return new MockApi(); }
    public static final class MockApi {
        public MockProxy getDSIProxy() { return new MockProxy(); }
    }
    public static final class MockProxy {
        public Object getService(Object ctx, Class cls) {
            if (cls == null) return null;
            String n = cls.getName();
            if ("org.dsi.ifc.caraircondition.DSICarAirCondition".equals(n)) return new org.dsi.ifc.caraircondition.MockAirconService();
            if ("org.dsi.ifc.carlight.DSICarLight".equals(n)) return new org.dsi.ifc.carlight.MockCarLightService();
            if ("org.dsi.ifc.carseat.DSICarSeat".equals(n)) return new org.dsi.ifc.carseat.MockCarSeatService();
            if ("org.dsi.ifc.cardrivingcharacteristics.DSICarDrivingCharacteristics".equals(n)) return new org.dsi.ifc.cardrivingcharacteristics.MockDrivingCharService();
            if ("org.dsi.ifc.careco.DSICarEco".equals(n)) return new org.dsi.ifc.careco.MockCarEcoService();
            if ("org.dsi.ifc.carkombi.DSICarKombi".equals(n)) return new org.dsi.ifc.carkombi.MockCarKombiService();
            if ("org.dsi.ifc.audio.DSISound".equals(n)) return new org.dsi.ifc.audio.MockSoundService();
            if ("de.vw.mib.dsi.carcomfort.DSICarComfort".equals(n)) {
                return preferMibCarComfort ? new de.vw.mib.dsi.carcomfort.MockMibCarComfortService() : null;
            }
            if ("org.dsi.ifc.carcomfort.DSICarComfort".equals(n)) {
                if (preferMibCarComfort) throw new RuntimeException("simulated MH2p org.dsi.ifc.carcomfort unsupported");
                return new org.dsi.ifc.carcomfort.MockCarComfortService();
            }
            if ("org.dsi.ifc.carparkingsystem.DSICarParkingSystem".equals(n)) return new org.dsi.ifc.carparkingsystem.MockCarParkingSystemService();
            if ("org.dsi.ifc.cardriverassistance.DSICarDriverAssistance".equals(n)) return new org.dsi.ifc.cardriverassistance.MockDriverAssistanceService();
            if ("org.dsi.ifc.wirelesscharging.DSIWirelessCharging".equals(n)) return new org.dsi.ifc.wirelesscharging.MockWirelessChargingService();
            if ("org.dsi.ifc.carvehiclestates.DSICarVehicleStates".equals(n)) return new org.dsi.ifc.carvehiclestates.MockCarVehicleStatesService();
            if ("org.dsi.ifc.powermanagement.DSIPowerManagement".equals(n)) return new org.dsi.ifc.powermanagement.MockPowerManagementService();
            if ("org.dsi.ifc.carauxheatercooler.DSICarAuxHeaterCooler".equals(n)) {
                throw new RuntimeException("simulated ECU offline");
            }
            return null;
        }
    }
}
