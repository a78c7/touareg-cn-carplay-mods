// SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
package vwvc;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileOutputStream;
import java.io.FileReader;
import java.lang.reflect.Array;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.lang.reflect.Proxy;
import java.util.Enumeration;
import java.util.Hashtable;
import java.util.Vector;
import org.dsi.ifc.base.DSIListener;

/**
 * 途锐 CR7 / MH2p 全车 DSI 能力（ViewOptions / Configuration）与只读状态全量体检探针。
 *
 * 设计红线（纯 Java 1.4 / IBM J9 -jcl:foun11 兼容）：
 *   1. 100% 纯只读、零写入：仅调用 setNotification / clearNotification，绝不调用任何 set/start/abort/request 写入方法；
 *   2. 平时零开销：不开启常驻额外订阅，仅在调用 GET /probe_all_vo 时按需绑定与采集；
 *   3. 免疫单服务异常：22 个服务逐个独立 try/catch 隔离，任一服务缺失、未配备或抛错绝不影响其它服务与核心控车；
 *   4. 高频防刷屏：严禁订阅高频采样属性（如 DYNAMICVEHICLEINFOHIGHFREQUENT / PDC 雷达测距流 / 瞬时油耗），
 *      且所有临时探针服务在采集窗口结束后默认自动 clearNotification 释放，不留常驻后台负荷；
 *   5. 复用核心服务既有句柄与 listener：对已由 ClimateController / VehicleExtController 绑定的 8 个服务，
 *      直接复用其既有 svc 与 listener 补充订阅低频扩展属性，绝不替换既有 listener。
 */
final class DsiAllVoProbe {
    private static final String FACTORY_NAME = "de.vw.mib.asl.framework.api.dsiproxy.DSIProxyFactory";
    private static final int MAX_DUMP_DEPTH = 6;
    private static final int MAX_ARRAY_LEN = 64;
    private static final int MAX_ASYNC_EX = 20;
    private static final int DEFAULT_WAIT_MS = 1500;
    private static final int MAX_WAIT_MS = 5000;

    // 实车默认镜像落盘路径（单测可临时覆盖）
    static String probeOutputPath = "/tmp/vw_all_vo_probe.json";

    private static final Object PROBE_LOCK = new Object();
    private static final Object DATA_LOCK = new Object();
    private static final Hashtable SERVICE_RECORDS = new Hashtable();

    private static volatile String lastJsonCache = null;
    private static volatile long lastProbeTs = 0L;

    /**
     * 核心控制器既有服务绑定快照（只读传递）。
     */
    static final class SharedBinding {
        final String key;
        final Object svc;
        final Class svcCls;
        final DSIListener listener;
        final int[] coreAttrs;

        SharedBinding(String key, Object svc, Class svcCls, DSIListener listener, int[] coreAttrs) {
            this.key = key;
            this.svc = svc;
            this.svcCls = svcCls;
            this.listener = listener;
            this.coreAttrs = coreAttrs;
        }
    }

    private static final class ServiceSpec {
        final String key;
        final String[] svcNames;
        final String[] lsnNames;
        final String[] explicitAttrs;
        final boolean autoScanViewOptions;

        ServiceSpec(String key, String[] svcNames, String[] lsnNames, String[] explicitAttrs, boolean autoScanViewOptions) {
            this.key = key;
            this.svcNames = svcNames;
            this.lsnNames = lsnNames;
            this.explicitAttrs = explicitAttrs;
            this.autoScanViewOptions = autoScanViewOptions;
        }
    }

    private static final class TempProbeHandle {
        final String key;
        final Object svc;
        final Class svcCls;
        final DSIListener listener;
        final int[] attrs;

        TempProbeHandle(String key, Object svc, Class svcCls, DSIListener listener, int[] attrs) {
            this.key = key;
            this.svc = svc;
            this.svcCls = svcCls;
            this.listener = listener;
            this.attrs = attrs;
        }
    }

    private static final class CallbackRecord {
        final String methodName;
        int count = 0;
        boolean hasValid = false;
        Object validPayload = null;
        int validFlag = -1;
        long validTs = 0L;
        Object lastPayload = null;
        int lastValidFlag = -1;
        long lastTs = 0L;

        CallbackRecord(String methodName) {
            this.methodName = methodName;
        }
    }

    private static final class ServiceRecord {
        final String key;
        String iface = null;
        String mode = "unbound";
        boolean bound = false;
        int subscribedAttrs = 0;
        int callbackCount = 0;
        int validCallbackCount = 0;
        String bindError = null;
        final Vector asyncExceptions = new Vector();
        final Hashtable callbacks = new Hashtable();

        ServiceRecord(String key) {
            this.key = key;
        }
    }

    private static final class ProbeSummary {
        final Hashtable equipped = new Hashtable();       // path -> CarViewOption
        final Hashtable notExistingBySvc = new Hashtable(); // svcKey -> Integer
        final Vector notExisting = new Vector();          // path String
        final Hashtable otherVo = new Hashtable();        // path -> CarViewOption
        final Hashtable configs = new Hashtable();        // path -> Object
    }

    /**
     * 全车 22 个关键 DSI 服务规格表（严格对照 MH2p lsd.jxe 接口定义）。
     */
    private static final ServiceSpec[] SERVICE_SPECS = new ServiceSpec[] {
        new ServiceSpec(
            "DSICarComfort",
            new String[] { "org.dsi.ifc.carcomfort.DSICarComfort", "de.vw.mib.dsi.carcomfort.DSICarComfort" },
            new String[] { "org.dsi.ifc.carcomfort.DSICarComfortListener", "de.vw.mib.dsi.carcomfort.DSICarComfortListener" },
            new String[] {
                "ATTR_RGSVIEWOPTIONS", "ATTR_DOORLOCKINGVIEWOPTIONS", "ATTR_WIPERVIEWOPTIONS",
                "ATTR_UGDOVIEWOPTIONS", "ATTR_RDKVIEWOPTIONS", "ATTR_MIRRORVIEWOPTIONS",
                "ATTR_BRAKEVIEWOPTIONS", "ATTR_SUNROOFFRONTVIEWOPTIONS", "ATTR_SUNROOFREARVIEWOPTIONS",
                "ATTR_VASVIEWOPTIONS", "ATTR_ITMVIEWOPTIONS", "ATTR_LIFTVIEWOPTIONS",
                "ATTR_CONVERTIBLETOPVIEWOPTIONS",
                "ATTR_DOORLOCKINGLOCKSTATUS", "ATTR_DOORLOCKINGWINDOWSTATUS",
                "ATTR_DOORLOCKINGBOOTOPEN", "ATTR_DOORLOCKINGBOOTCLOSE",
                "ATTR_DOORLOCKINGCLBOOTOPEN", "ATTR_DOORLOCKINGCLBOOTLOCK",
                "ATTR_DOORLOCKINGCOMFORTOPENSETTINGS", "ATTR_DOORLOCKINGTHEFTWARNINGSETTINGS",
                "ATTR_DOORLOCKINGUNLOCKINGMODE", "ATTR_DOORLOCKINGAUTOLOCK",
                "ATTR_DOORLOCKINGAUTOUNLOCK", "ATTR_DOORLOCKINGMIRRORPROTECTION",
                "ATTR_DOORLOCKINGCONFIRMATION", "ATTR_DOORLOCKINGRAINCLOSING",
                "ATTR_DOORLOCKINGWINDOWAUTOCLOSE", "ATTR_DOORLOCKINGKEYLESS",
                "ATTR_DOORLOCKINGTURNINDREPEAT", "ATTR_DOORLOCKINGREARBLIND",
                "ATTR_DOORLOCKINGBLINDSCONTROL", "ATTR_DOORLOCKINGBLINDSCONTROLEXTENDED",
                "ATTR_DOORLOCKINGLEFTSIDEBLINDCONTROL", "ATTR_DOORLOCKINGRIGHTSIDEBLINDCONTROL",
                "ATTR_DOORLOCKINGACTIVEUSER", "ATTR_DOORLOCKINGUSERPROFILEONOFF",
                "ATTR_SUNROOFFRONTSUNROOFSTATE", "ATTR_SUNROOFREARSUNROOFSTATE",
                "ATTR_SUNROOFFRONTBLINDSTATE", "ATTR_SUNROOFREARBLINDSTATE",
                "ATTR_MIRRORLOWERING", "ATTR_MIRRORSYNCADJUST", "ATTR_MIRRORFOLDING",
                "ATTR_MIRRORDIMMING", "ATTR_MIRRORHEATING", "ATTR_MIRRORLOWERINGTEMPDISABLED",
                "ATTR_WIPERSERVICEPOSITION", "ATTR_WIPERRAINSENSORONOFF", "ATTR_WIPERRAINSENSORCONFIG",
                "ATTR_WIPERREARWIPING", "ATTR_WIPERTEARSWIPING", "ATTR_WIPERWINTERPOSITION",
                "ATTR_EASYENTRYSTEERINGCOLUMN",
                "ATTR_BRAKEELECTRICALPARKING", "ATTR_BRAKEAUTOHOLD", "ATTR_BRAKEESCMODE", "ATTR_BRAKEHDCMODE",
                "ATTR_RDKSYSTEMONOFF", "ATTR_RDKTIREDISPLAY", "ATTR_RDKPRESSURELEVEL",
                "ATTR_RDKSELECTEDWHEELTYPE", "ATTR_RDKSPEEDLIMIT", "ATTR_RDKTIRESETUPSELECTEDTIRE",
                "ATTR_RDKDIFFERENTIALPRESSURE", "ATTR_RDKRESIDUALBATTERYLIFETIME", "ATTR_RDKRACECIRCUITMODE",
                "ATTR_RGSPRESENSESYSTEM", "ATTR_RGSPRESENSEWARNING", "ATTR_RGSPRECRASHSYSTEM",
                "ATTR_RGSPRESENSEDISTANCEWARNING",
                "ATTR_LIFTMANUALLIFT", "ATTR_LIFTSMARTLIFT", "ATTR_LIFTSTATE", "ATTR_LIFTWARNING",
                "ATTR_VASBRIGHTNESS", "ATTR_VASTURNVIEW", "ATTR_VASHIGHWAYVIEW", "ATTR_VASPARKVIEW",
                "ATTR_ITMUNIQUEID", "ATTR_ITMSYSTEMONOFF"
            },
            true
        ),
        new ServiceSpec(
            "DSICarParkingSystem",
            new String[] { "org.dsi.ifc.carparkingsystem.DSICarParkingSystem" },
            new String[] { "org.dsi.ifc.carparkingsystem.DSICarParkingSystemListener" },
            new String[] {
                "ATTR_PARKINGSYSTEMVIEWOPTIONS", "ATTR_WCVIEWOPTIONS",
                "ATTR_PDCMANEUVERASSISTCONFIG", "ATTR_PDCIPACONFIG", "ATTR_VPSEXTCAMCONFIG",
                "ATTR_PDCSYSTEMONOFF", "ATTR_PDCMUTE", "ATTR_PDCDEFAULTPARKINGMODE",
                "ATTR_PDCOPSAUTOACTIVATION", "ATTR_PDCFLANKGUARD", "ATTR_PDCOFFROADMODE",
                "ATTR_PDCPARKBOXVISUALISATION", "ATTR_PDCOPSVISUALISATIONPOSITION",
                "ATTR_PDCTRAILERHITCHED", "ATTR_PDCFAILURE", "ATTR_PDCINFO",
                "ATTR_PDCMANEUVERASSIST", "ATTR_PDCMANEUVERASSISTSTATE",
                "ATTR_PDCPLASYSTEMSTATE", "ATTR_PDCPILOPASYSTEMSTATE",
                "ATTR_PDCVOLUMEFRONT", "ATTR_PDCVOLUMEREAR", "ATTR_PDCVOLUMELEFT", "ATTR_PDCVOLUMERIGHT",
                "ATTR_PDCSOUNDREPRODUCTION",
                "ATTR_VPSSYSTEMONOFF", "ATTR_VPSSYSTEMSTATE", "ATTR_VPSCAMERASTATES",
                "ATTR_VPSCAMERACLEANING", "ATTR_VPSDEFAULTVIEW", "ATTR_VPSSWITCH2D3D",
                "ATTR_VPS3DBIRDVIEW", "ATTR_VPSOPSOVERLAY", "ATTR_VPSDYNAMICPARKINGMODE",
                "ATTR_VPSGUIDELINES", "ATTR_VPSRIMPROTECTION", "ATTR_VPSEXTCAMMANACTIVATION",
                "ATTR_VPSVIDEOINFO", "ATTR_VPSFAILURE", "ATTR_VPSFOLLOWUPTIME",
                "ATTR_VPSBRIGHTNESS", "ATTR_VPSCONTRAST", "ATTR_VPSCOLOR",
                "ATTR_ARASYSTEMSTATE", "ATTR_ARAREMOTEARASYSTEMSTATE",
                "ATTR_WCSYSTEMONOFF", "ATTR_WCAUTOACTIVATION", "ATTR_WCVEHICLEPANELINFO", "ATTR_WCPANELPOSITION"
            },
            true
        ),
        new ServiceSpec(
            "DSICarDrivingCharacteristics",
            new String[] {
                "org.dsi.ifc.cardrivingcharacteristics.DSICarDrivingCharacteristics",
                "de.vw.mib.dsi.cardrivingcharacteristics.DSICarDrivingCharacteristics"
            },
            new String[] {
                "org.dsi.ifc.cardrivingcharacteristics.DSICarDrivingCharacteristicsListener",
                "de.vw.mib.dsi.cardrivingcharacteristics.DSICarDrivingCharacteristicsListener"
            },
            new String[] {
                "ATTR_CHARISMAVIEWOPTIONS", "ATTR_SUSPENSIONCONTROLVIEWOPTIONS",
                "ATTR_TADVIEWOPTIONS", "ATTR_SPOILERVIEWOPTIONS",
                "ATTR_SOUNDVIEWOPTIONS", "ATTR_ENGINEFUNCTIONSVIEWOPTIONS",
                "ATTR_CHARISMAACTIVEPROFILE", "ATTR_CHARISMAACTIVEOPERATIONMODE",
                "ATTR_CHARISMATRAILERDETECTION", "ATTR_CHARISMATRAILERSETTING",
                "ATTR_CHARISMAPROGBUTTON", "ATTR_CHARISMASOUND", "ATTR_CHARISMAHYBRIDSPORT",
                "ATTR_SUSPENSIONCONTROLLIFTMODE", "ATTR_SUSPENSIONCONTROLCARJACKMODE",
                "ATTR_SUSPENSIONCONTROLTRAILERMODE", "ATTR_SUSPENSIONCONTROLLOADINGMODE",
                "ATTR_SUSPENSIONCONTROLACTIVEPROFILE", "ATTR_SUSPENSIONCONTROLACCESSIBLEAIRPROFILES",
                "ATTR_SUSPENSIONCONTROLACCESSIBLEDRCPROFILES", "ATTR_SUSPENSIONCONTROLVEHICLESTATUS",
                "ATTR_SUSPENSIONCONTROLACTIVEMODE", "ATTR_SUSPENSIONCONTROLCURRENTLEVEL",
                "ATTR_SUSPENSIONCONTROLTARGETLEVEL", "ATTR_SUSPENSIONCONTROLHEIGHTINFO",
                "ATTR_SUSPENSIONCONTROLSNOWCHAINMODE", "ATTR_SUSPENSIONCONTROLLIFTMODEMOVINGSTATE",
                "ATTR_SUSPENSIONCONTROLTIRETEMPERATURE", "ATTR_SUSPENSIONCONTROLDAMPERINFO",
                "ATTR_SUSPENSIONCONTROLTORQUEMANAGEMENT", "ATTR_SUSPENSIONCONTROLEAWSACTUATORINFO",
                "ATTR_EABCEASYENTRY", "ATTR_EABCPITCHCONTROL", "ATTR_EABCSPECIALPOSITION", "ATTR_EABCPREVIEW",
                "ATTR_SOUNDSYSTEMONOFF", "ATTR_SOUNDONOFF", "ATTR_SOUNDSTYLE",
                "ATTR_ENGINEFUNCTIONSDOUBLECLUTCH", "ATTR_TADVEHICLEINFO",
                "ATTR_TADCURRENTROLLANGLE", "ATTR_TADCURRENTPITCHANGLE",
                "ATTR_SPOILERSYSTEMONOFF", "ATTR_SPOILERSTATE"
            },
            true
        ),
        new ServiceSpec(
            "DSICarDriverAssistance",
            new String[] {
                "org.dsi.ifc.cardriverassistance.DSICarDriverAssistance",
                "de.vw.mib.dsi.cardriverassistance.DSICarDriverAssistance"
            },
            new String[] {
                "org.dsi.ifc.cardriverassistance.DSICarDriverAssistanceListener",
                "de.vw.mib.dsi.cardriverassistance.DSICarDriverAssistanceListener"
            },
            new String[] {
                "ATTR_SWAVIEWOPTIONS", "ATTR_NVVIEWOPTIONS", "ATTR_LDWHCAVIEWOPTIONS",
                "ATTR_ACCVIEWOPTIONS", "ATTR_AWVVIEWOPTIONS", "ATTR_TSDVIEWOPTIONS",
                "ATTR_MKEVIEWOPTIONS", "ATTR_PAVIEWOPTIONS", "ATTR_FTAVIEWOPTIONS",
                "ATTR_FASPROFILESVIEWOPTIONS", "ATTR_CHASSISCONTROLVIEWOPTIONS",
                "ATTR_PACONFIGINFORMATION", "ATTR_PACONFIGWARNING",
                "ATTR_NVACTIVATION", "ATTR_NVSYSTEM", "ATTR_NVBRIGHTNESS", "ATTR_NVCONTRAST",
                "ATTR_NVOBJECTDETECTION", "ATTR_NVDISPLAY", "ATTR_NVSOUND", "ATTR_NVSYMBOL",
                "ATTR_NVWARNINGTIMEGAP", "ATTR_NVZOOMPANNING",
                "ATTR_SWASYSTEM", "ATTR_SWABRIGHTNESS", "ATTR_SWAWARNINGTIME",
                "ATTR_SWARCTA", "ATTR_SWAEXITASSIST", "ATTR_SWARCTABRAKEINTERVENTION",
                "ATTR_LDWHCASYSTEMONOFF", "ATTR_LDWONOFF", "ATTR_HCAINTERVENTIONSTYLE",
                "ATTR_HCATOLERANCELEVEL", "ATTR_LDWWARNINGTIME", "ATTR_LDWSTEERINGWHEELVIBRATION",
                "ATTR_LDWHCAEMERGENCYASSIST", "ATTR_LDWHCAWARNINGSOUND", "ATTR_LDWHCASPORTDRIVERECOGNITION",
                "ATTR_ACCDRIVINGPROGRAM", "ATTR_ACCTIMEGAP", "ATTR_ACCDEFAULTMODE",
                "ATTR_ACCCURVEASSIST", "ATTR_ACCCURVEASSISTEXTENDED", "ATTR_ACCSPEEDLIMITADOPTION",
                "ATTR_ACCSPEEDLIMITOFFSET", "ATTR_ACCTRAFFICJAMASSIST", "ATTR_ACCDISTANCEWARNING",
                "ATTR_ACCTURNASSIST", "ATTR_ACCEVASIVESTEERINGSUPPORT", "ATTR_ACCCROSSRAIL",
                "ATTR_PACCSYSTEMSTATE", "ATTR_PACCDRIVINGPROGRAM",
                "ATTR_AWVSYSTEM", "ATTR_AWVWARNING", "ATTR_AWVEMERGENCYBRAKE", "ATTR_AWVDISTANCEWARNING",
                "ATTR_TSDSYSTEMONOFF", "ATTR_TSDSIGN1", "ATTR_TSDSIGN2", "ATTR_TSDSIGN3",
                "ATTR_TSDROADSIGNFILTER", "ATTR_TSDSPEEDWARNINGTHRESHOLD",
                "ATTR_MKESYSTEMONOFF", "ATTR_MKEDRIVINGTIME",
                "ATTR_PASYSTEMONOFF", "ATTR_CURVEASSISTSYSTEMONOFF",
                "ATTR_FTASYSTEMONOFF", "ATTR_FASACTIVEPROFILE", "ATTR_CHASSISCONTROLWETDETECTIONWARNING"
            },
            true
        ),
        new ServiceSpec(
            "DSICarSeat",
            new String[] { "org.dsi.ifc.carseat.DSICarSeat" },
            new String[] { "org.dsi.ifc.carseat.DSICarSeatListener" },
            new String[] {
                "ATTR_SEATVIEWOPTIONS", "ATTR_SEATPNEUMATICVIEWOPTIONS",
                "ATTR_SEATRADIOKEYAUTOMATIC", "ATTR_SEATSPECIALPOSITION", "ATTR_SEATSPECIALPOSITIONREARCODRIVER",
                "ATTR_SEATCODRIVERSETTINGSFROMDRIVER", "ATTR_SEATCODRIVERSETTINGSFROMREAR",
                "ATTR_SEATCODRIVERSETTINGSFROMREARACTIVATION",
                "ATTR_SEATEASYENTRYFRONTLEFT", "ATTR_SEATEASYENTRYFRONTRIGHT",
                "ATTR_SEATEASYENTRYREARLEFT", "ATTR_SEATEASYENTRYREARRIGHT",
                "ATTR_SEATADJUSTMENT1RL", "ATTR_SEATADJUSTMENT1RR",
                "ATTR_SEATADJUSTMENT2RL", "ATTR_SEATADJUSTMENT2RR",
                "ATTR_SEATCONTENT", "ATTR_SEATRESTSEATSTATUS",
                "ATTR_SEATFOLDHEADRESTREARDRIVER", "ATTR_SEATFOLDHEADRESTREARCODRIVER",
                "ATTR_SEATMASSAGEDATA1RL", "ATTR_SEATMASSAGEDATA1RR",
                "ATTR_SEATMASSAGESWITCHER1RL", "ATTR_SEATMASSAGESWITCHER1RR",
                "ATTR_SEATPREMIUMMASSAGEDATA1RL", "ATTR_SEATPREMIUMMASSAGEDATA1RR",
                "ATTR_SEATPREMIUMMASSAGESWITCHER1RL", "ATTR_SEATPREMIUMMASSAGESWITCHER1RR",
                "ATTR_SEATPNEUMATICCODRIVERSETTINGSFROMDRIVER",
                "ATTR_SEATPNEUMATICMASSAGEDATA1RL", "ATTR_SEATPNEUMATICMASSAGEDATA1RR",
                "ATTR_SEATPNEUMATICCONTENT"
            },
            true
        ),
        new ServiceSpec(
            "DSICarLight",
            new String[] { "org.dsi.ifc.carlight.DSICarLight", "de.vw.mib.dsi.carlight.DSICarLight" },
            new String[] { "org.dsi.ifc.carlight.DSICarLightListener", "de.vw.mib.dsi.carlight.DSICarLightListener" },
            new String[] {
                "ATTR_INTLIGHTVIEWOPTIONS", "ATTR_EXTLIGHTVIEWOPTIONS", "ATTR_AHCVIEWOPTIONS",
                "ATTR_INTLIGHTSTATE", "ATTR_INTLIGHTCOLOUR", "ATTR_INTLIGHTBRIGHTNESS",
                "ATTR_INTLIGHTACTIVEPROFILE", "ATTR_INTLIGHTAMBIENTLIGHTCOLOR", "ATTR_INTLIGHTCONTOURLIGHTCOLOR",
                "ATTR_INTLIGHTENVIRONMENT", "ATTR_INTLIGHTSPEED", "ATTR_INTLIGHTTEMPERATURE",
                "ATTR_INTLIGHTFOLLOWUPTIME", "ATTR_INTLIGHTDOORCONTACT",
                "ATTR_INTLIGHTILLUMINATIONPROFILE1",
                "ATTR_INTLIGHTREADINGLIGHTSWITCHZONELEFT", "ATTR_INTLIGHTREADINGLIGHTSWITCHZONERIGHT",
                "ATTR_INTLIGHTREADINGLIGHTSETUPZONELEFT", "ATTR_INTLIGHTREADINGLIGHTSETUPZONERIGHT",
                "ATTR_EXTLIGHTCOMINGHOME", "ATTR_EXTLIGHTLEAVINGHOME", "ATTR_EXTLIGHTSWITCHONSENSITIVITY",
                "ATTR_EXTLIGHTDAYLIGHT", "ATTR_EXTLIGHTTOURIST", "ATTR_EXTLIGHTADAPTIVE",
                "ATTR_EXTLIGHTHEADLIGHTSYSTEM", "ATTR_EXTLIGHTGLIDINGSYSTEM", "ATTR_EXTLIGHTMOTORWAYBLINKING",
                "ATTR_EXTLIGHTMASKEDHIGHBEAM", "ATTR_EXTLIGHTLASERLIGHT", "ATTR_EXTLIGHTAUTOMATICLIGHT",
                "ATTR_EXTLIGHTSIGNATURELIGHT", "ATTR_EXTLIGHTHEADLIGHTRANGE",
                "ATTR_EXTLIGHTADVANCEDLEAVINGHOME", "ATTR_EXTLIGHTADVANCEDCOMINGHOME",
                "ATTR_EXTLIGHTLIGHTGUIDANCE", "ATTR_EXTLIGHTLIGHTASSISTANCE",
                "ATTR_AHCSYSTEMONOFF", "ATTR_AHCCALIBRATIONSTATE"
            },
            true
        ),
        new ServiceSpec(
            "DSICarAirCondition",
            new String[] { "org.dsi.ifc.caraircondition.DSICarAirCondition" },
            new String[] { "org.dsi.ifc.caraircondition.DSICarAirConditionListener" },
            new String[] {
                "ATTR_AIRCONVIEWOPTIONSMASTER", "ATTR_AIRCONVIEWOPTIONSROW1",
                "ATTR_AIRCONVIEWOPTIONSROW2", "ATTR_AIRCONVIEWOPTIONSROW3",
                "ATTR_AIRCONFRESHAIRCONFIG", "ATTR_AIRCONFRESHAIRSTATE",
                "ATTR_AIRCONFRONTWINDOWHEATER", "ATTR_AIRCONFRONTWINDOWHEATERAUTO",
                "ATTR_AIRCONRESIDUALHEAT", "ATTR_AIRCONAIRCIRCULATIONAUTO",
                "ATTR_AIRCONAIRCIRCULATIONSENSITIVITY", "ATTR_AIRCONINDIRECTVENTILATION",
                "ATTR_AIRCONHEATER", "ATTR_AIRCONREARAUXHEATER",
                "ATTR_AIRCONREARCONTROL", "ATTR_AIRCONREARCONTROLFONDPLUS",
                "ATTR_AIRCONAIRQUALITY", "ATTR_AIRCONAIRQUALITY2INCAR", "ATTR_AIRCONAIRQUALITY2OUTSIDE",
                "ATTR_AIRCONACALL", "ATTR_AIRCONBEHAVIORMODE", "ATTR_AIRCONSIDEWINDOWDEFROST", "ATTR_AIRCONSOLAR",
                "ATTR_AIRCONFOOTHEATERROW1", "ATTR_AIRCONFOOTWELLTEMPZONE1", "ATTR_AIRCONFOOTWELLTEMPZONE2",
                "ATTR_AIRCONSEATVENTILATIONZONE3", "ATTR_AIRCONSEATVENTILATIONZONE4",
                "ATTR_AIRCONIONISATORZONE1", "ATTR_AIRCONIONISATORZONE2",
                "ATTR_AIRCONCLIMATESTATEZONE1", "ATTR_AIRCONCLIMATESTATEZONE2",
                "ATTR_AIRCONBODYCLOSEMEASURESZONE1", "ATTR_AIRCONBODYCLOSEMEASURESZONE2",
                "ATTR_AIRCONPUREAIREXTENDED", "ATTR_AIRCONSTEERINGWHEELHEATER"
            },
            true
        ),
        new ServiceSpec(
            "DSISound",
            new String[] { "org.dsi.ifc.audio.DSISound" },
            new String[] { "org.dsi.ifc.audio.DSISoundListener" },
            new String[] {
                "ATTR_ACTIVEAMPLIFIERCAPABILITIES",
                "ATTR_PRESETEQLIST", "ATTR_PRESETPOSITIONLIST", "ATTR_PRESETEQ", "ATTR_PRESETPOSITION",
                "ATTR_VOLUME", "ATTR_VOLUMERANGE", "ATTR_ONVOLUMELIMIT", "ATTR_ONVOLUMELIMITRANGE",
                "ATTR_BALANCE", "ATTR_BALANCERANGE", "ATTR_FADER", "ATTR_FADERRANGE",
                "ATTR_BASS", "ATTR_BASSRANGE", "ATTR_MIDDLE", "ATTR_MIDDLERANGE",
                "ATTR_TREBLE", "ATTR_TREBLERANGE",
                "ATTR_SUBWOOFER", "ATTR_SUBWOOFERRANGE", "ATTR_SUBWOOFERACTIVITY",
                "ATTR_SURROUNDONOFF", "ATTR_SURROUNDLEVEL", "ATTR_SURRLEVELRANGE",
                "ATTR_THREEDMODE", "ATTR_THREEDMODERANGE",
                "ATTR_SOUNDSHAPEACTIVE", "ATTR_SOUNDSHAPE", "ATTR_SOUNDSHAPERANGE",
                "ATTR_EQUALIZER", "ATTR_EQUALIZERRANGE",
                "ATTR_NOISECOMPENSATION", "ATTR_NOISECOMPENSATIONRANGE",
                "ATTR_VOLUMEFOCUS", "ATTR_MUTEPINSTATE", "ATTR_MUTETHEFTPROTECTION",
                "ATTR_ICCAVAILABLE", "ATTR_PROFILESTATE", "ATTR_WELCOMESOUNDACTIVE", "ATTR_LEAVINGSOUNDACTIVE"
            },
            false
        ),
        new ServiceSpec(
            "DSIAudioManagement",
            new String[] { "org.dsi.ifc.audio.DSIAudioManagement" },
            new String[] { "org.dsi.ifc.audio.DSIAudioManagementListener" },
            new String[] {
                "ATTR_AMAVAILABLE", "ATTR_ACTIVECONNECTION", "ATTR_ACTIVEENTERTAINMENTCONNECTION"
            },
            false
        ),
        new ServiceSpec(
            "DSIWirelessCharging",
            new String[] { "org.dsi.ifc.wirelesscharging.DSIWirelessCharging" },
            new String[] { "org.dsi.ifc.wirelesscharging.DSIWirelessChargingListener" },
            new String[] {
                "ATTR_CHARGINGINFO", "ATTR_BATTERYLEVEL"
            },
            false
        ),
        new ServiceSpec(
            "DSICarAuxHeaterCooler",
            new String[] { "org.dsi.ifc.carauxheatercooler.DSICarAuxHeaterCooler" },
            new String[] { "org.dsi.ifc.carauxheatercooler.DSICarAuxHeaterCoolerListener" },
            new String[] {
                "ATTR_AUXHEATERCOOLERVIEWOPTIONS", "ATTR_AUXHEATERCOOLERSTATE",
                "ATTR_AUXHEATERCOOLERONOFF", "ATTR_AUXHEATERCOOLERMODE", "ATTR_AUXHEATERCOOLERMODE2",
                "ATTR_AUXHEATERCOOLERENGINEHEATER", "ATTR_AUXHEATERCOOLERREMAININGTIME",
                "ATTR_AUXHEATERCOOLERRUNNINGTIME", "ATTR_AUXHEATERCOOLERDEFAULTSTARTMODE",
                "ATTR_AUXHEATERCOOLERACTIVETIMER", "ATTR_AUXHEATERCOOLERCURRENTHEATERSTATE",
                "ATTR_AUXHEATERCOOLERERRORREASON", "ATTR_AUXHEATERCOOLERTARGETTEMPERATURE",
                "ATTR_AUXHEATERCOOLERWINDOWHEATING", "ATTR_AUXHEATERCOOLERUNLOCKCLIMATING"
            },
            true
        ),
        new ServiceSpec(
            "DSICarKombi",
            new String[] { "org.dsi.ifc.carkombi.DSICarKombi" },
            new String[] { "org.dsi.ifc.carkombi.DSICarKombiListener" },
            new String[] {
                "ATTR_HUDVIEWOPTIONS", "ATTR_SIAVIEWOPTIONS", "ATTR_BCVIEWOPTIONS", "ATTR_DCVIEWOPTIONS",
                "ATTR_HUDSYSTEMONOFF", "ATTR_HUDBRIGHTNESS", "ATTR_HUDHEIGHTADJUSTMENT",
                "ATTR_HUDCOLOUR", "ATTR_HUDCONTENT", "ATTR_HUDPRESETS", "ATTR_HUDCOLLECTIVETOPICS",
                "ATTR_HUDAUTOSKINSWITCH", "ATTR_HUDROTATIONADJUSTMENT", "ATTR_HUDINFO", "ATTR_HUDLICENSE",
                "ATTR_SIASERVICEDATA", "ATTR_SIAOILINSPECTION", "ATTR_SIADAILYAVERAGEMILEAGE",
                "ATTR_DCBRIGHTNESS", "ATTR_DCVOLUME", "ATTR_DCDISPLAYVIEWCONFIGURATION",
                "ATTR_DCACTIVEDISPLAYPRESET", "ATTR_DCDISPLAYDEPENDENCYSETUP", "ATTR_DCLEDCONFIGURATION",
                "ATTR_DCAUTOSKINSWITCH", "ATTR_DCADDITIONALINSTRUMENTSETUP", "ATTR_DCADDITIONALINSTRUMENT2SETUP",
                "ATTR_BCINDICATIONS", "ATTR_BCTOTALDISTANCE", "ATTR_BCTANKLEVEL1", "ATTR_BCTANKLEVEL2",
                "ATTR_BCOILTEMPERATUREVALUE", "ATTR_BCCOOLANTTEMPERATURE", "ATTR_BCOUTSIDETEMPERATURE",
                "ATTR_BCTOTALCURRENTRANGE", "ATTR_BCSHORTTERMGENERAL", "ATTR_BCLONGTERMGENERAL", "ATTR_BCCYCLEGENERAL",
                "ATTR_BCDIGITALSPEED", "ATTR_BCSPEEDWARNING",
                "ATTR_BCREARSEATBELTWARNING", "ATTR_BCVZADISPLAY", "ATTR_BCVZAMFA", "ATTR_COMPASSINFO"
            },
            true
        ),
        new ServiceSpec(
            "DSICarEco",
            new String[] { "org.dsi.ifc.careco.DSICarEco" },
            new String[] { "org.dsi.ifc.careco.DSICarEcoListener" },
            new String[] {
                "ATTR_EAVIEWOPTIONS", "ATTR_STARTSTOPVIEWOPTIONS", "ATTR_BCMEVIEWOPTIONS", "ATTR_RDVIEWOPTIONS",
                "ATTR_EASTARTSTOP", "ATTR_STARTSTOPSTATE", "ATTR_STARTSTOPCOLLECTEDREASONS",
                "ATTR_EASYSTEM", "ATTR_EAPEDALJERK", "ATTR_EAFREEWHEELING",
                "ATTR_EAINTELLIGENTRECUPERATION", "ATTR_EAPREDICTIVEHINTS",
                "ATTR_BCMEENERGYFLOWCOMFORT", "ATTR_BCMERANGEGAINTOTAL", "ATTR_BCMECURRENTRANGE", "ATTR_RDCURRENTRANGE"
            },
            true
        ),
        new ServiceSpec(
            "DSICarVehicleStates",
            new String[] { "org.dsi.ifc.carvehiclestates.DSICarVehicleStates" },
            new String[] { "org.dsi.ifc.carvehiclestates.DSICarVehicleStatesListener" },
            new String[] {
                "ATTR_OILLEVELVIEWOPTION", "ATTR_VINVIEWOPTION", "ATTR_KEYVIEWOPTION",
                "ATTR_VEHICLEINFOVIEWOPTIONS",
                "ATTR_DYNAMICVEHICLEINFOHIGHFREQUENTVIEWOPTIONS",
                "ATTR_DYNAMICVEHICLEINFOMIDFREQUENTVIEWOPTIONS",
                "ATTR_SEMISTATICVEHICLEDATAVIEWOPTIONS",
                "ATTR_OILLEVELDATA", "ATTR_VINDATA", "ATTR_KEYDATA",
                "ATTR_SEMISTATICVEHICLEDATA", "ATTR_DYNAMICVEHICLEINFOSCR",
                "ATTR_DYNAMICVEHICLEINFOMIDFREQUENT", "ATTR_DRVSCHOOLSYSTEM"
            },
            true
        ),
        new ServiceSpec(
            "DSIGeneralVehicleStates",
            new String[] {
                "org.dsi.ifc.generalvehiclestates.DSIGeneralVehicleStates",
                "de.vw.mib.dsi.generalvehiclestates.DSIGeneralVehicleStates"
            },
            new String[] {
                "org.dsi.ifc.generalvehiclestates.DSIGeneralVehicleStatesListener",
                "de.vw.mib.dsi.generalvehiclestates.DSIGeneralVehicleStatesListener"
            },
            new String[] {
                "ATTR_DSSSVIEWOPTION", "ATTR_SERVICEKEYVIEWOPTION", "ATTR_TLOVIEWOPTIONS", "ATTR_RGBVALUESVIEWOPTION",
                "ATTR_TANKINFO", "ATTR_DIMMEDHEADLIGHT", "ATTR_ACOUSTICPARKINGSYSTEM",
                "ATTR_DISPLAYDAYNIGHTDESIGN", "ATTR_REVERSEGEAR", "ATTR_VEHICLESTANDSTILL",
                "ATTR_PARKINGBRAKE", "ATTR_PERSONALIZATIONSTATUS", "ATTR_AUTOMATICGEARSHIFTTRANSMODE",
                "ATTR_STPSTATE", "ATTR_APPCONNECTTRIGGER", "ATTR_FASPROFILEBUTTON",
                "ATTR_EMERGENCYASSISTVOLLOWERING", "ATTR_RGBVALUES"
            },
            true
        ),
        new ServiceSpec(
            "DSIPowerManagement",
            new String[] { "org.dsi.ifc.powermanagement.DSIPowerManagement" },
            new String[] { "org.dsi.ifc.powermanagement.DSIPowerManagementListener" },
            new String[] {
                "ATTR_POWERMANAGEMENTSTATE", "ATTR_POWERMANAGEMENTSTATERIGHT",
                "ATTR_BEMSTATE", "ATTR_CLAMPSIGNAL", "ATTR_CHILDLOCKSTATE",
                "ATTR_LASTON", "ATTR_RVCACTIVE", "ATTR_CLIMATECONTROLREQUEST",
                "ATTR_CARLOCKED", "ATTR_DRIVERDOOROPENED"
            },
            false
        ),
        new ServiceSpec(
            "DSICarSpecialFunctions",
            new String[] { "org.dsi.ifc.carspecialfunctions.DSICarSpecialFunctions" },
            new String[] { "org.dsi.ifc.carspecialfunctions.DSICarSpecialFunctionsListener" },
            new String[] {
                "ATTR_CMVIEWOPTIONS", "ATTR_DAFVIEWOPTIONS",
                "ATTR_CMSYSTEMONOFF", "ATTR_CMWLANINFO", "ATTR_CMBTSERVICENAME",
                "ATTR_CMSELECTEDDEVICE", "ATTR_DAFDATATRANSMISSIONINFO"
            },
            true
        ),
        new ServiceSpec(
            "DSICarTimeUnitsLanguage",
            new String[] { "org.dsi.ifc.cartimeunitslanguage.DSICarTimeUnitsLanguage" },
            new String[] { "org.dsi.ifc.cartimeunitslanguage.DSICarTimeUnitsLanguageListener" },
            new String[] {
                "ATTR_CLOCKVIEWOPTIONS", "ATTR_UNITMASTERVIEWOPTIONS",
                "ATTR_MENULANGUAGE", "ATTR_TEMPERATUREUNIT", "ATTR_DISTANCEUNIT",
                "ATTR_SPEEDUNIT", "ATTR_PRESSUREUNIT", "ATTR_VOLUMEUNIT",
                "ATTR_CONSUMPTIONPETROLUNIT", "ATTR_CONSUMPTIONELECTRICUNIT", "ATTR_WEIGHTUNIT", "ATTR_SKIN",
                "ATTR_CLOCKDATE", "ATTR_CLOCKTIME", "ATTR_CLOCKSOURCE", "ATTR_CLOCKTIMEZONEOFFSET",
                "ATTR_CLOCKFORMAT", "ATTR_DATEFORMAT"
            },
            true
        ),
        new ServiceSpec(
            "DSICarStatistics",
            new String[] { "org.dsi.ifc.carstatistics.DSICarStatistics" },
            new String[] { "org.dsi.ifc.carstatistics.DSICarStatisticsListener" },
            new String[] {
                "ATTR_STATISTICVIEWOPTIONS", "ATTR_STATISTICRESETINDICATOR"
            },
            true
        ),
        new ServiceSpec(
            "DSICarStopWatch",
            new String[] { "org.dsi.ifc.carstopwatch.DSICarStopWatch" },
            new String[] { "org.dsi.ifc.carstopwatch.DSICarStopWatchListener" },
            new String[] {
                "ATTR_STOPWATCHVIEWOPTIONS", "ATTR_STOPWATCHSTATE"
            },
            true
        ),
        new ServiceSpec(
            "DSICarHybrid",
            new String[] { "org.dsi.ifc.carhybrid.DSICarHybrid", "de.vw.mib.dsi.carhybrid.DSICarHybrid" },
            new String[] { "org.dsi.ifc.carhybrid.DSICarHybridListener", "de.vw.mib.dsi.carhybrid.DSICarHybridListener" },
            new String[] {
                "ATTR_HYBRIDVIEWOPTIONS", "ATTR_BATTERYCONTROLVIEWOPTIONS",
                "ATTR_HYBRIDENERGYFLOWSTATE", "ATTR_BATTERYCONTROLCHARGESTATE",
                "ATTR_BATTERYCONTROLWCCHARGESTATE", "ATTR_BATTERYCONTROLWCCONNECTIONSTATE",
                "ATTR_BATTERYCONTROLWCSYSTEMSTATE"
            },
            true
        ),
        new ServiceSpec(
            "DSITrafficRegulation",
            new String[] { "org.dsi.ifc.trafficregulation.DSITrafficRegulation" },
            new String[] { "org.dsi.ifc.trafficregulation.DSITrafficRegulationListener" },
            new String[] {
                "ATTR_CURRENTTRAFFICSIGN", "ATTR_TRAILERSTATUS"
            },
            false
        )
    };

    private DsiAllVoProbe() {}

    /**
     * 核心控制器收到回调时顺手抄送（极低开销，绝不抛异常，不持有重锁）。
     */
    static void onSharedCallback(String svcKey, String methodName, Object[] args) {
        if (svcKey == null || methodName == null || args == null || args.length == 0) return;
        if (!methodName.startsWith("update") && !"asyncException".equals(methodName)) return;
        try {
            recordCallbackInternal(svcKey, methodName, args);
        } catch (Throwable ignored) {}
    }

    private static void recordCallbackInternal(String svcKey, String methodName, Object[] args) {
        long now = System.currentTimeMillis();
        synchronized (DATA_LOCK) {
            ServiceRecord rec = getOrCreateRecordLocked(svcKey);
            if ("asyncException".equals(methodName)) {
                if (rec.asyncExceptions.size() < MAX_ASYNC_EX) {
                    StringBuffer eb = new StringBuffer();
                    for (int i = 0; i < args.length; i++) {
                        if (i > 0) eb.append(" | ");
                        eb.append(String.valueOf(args[i]));
                    }
                    rec.asyncExceptions.addElement(eb.toString());
                }
                return;
            }
            if (!methodName.startsWith("update")) return;

            rec.callbackCount++;
            int validFlag = -1;
            Object payload;
            if (args.length == 1) {
                payload = args[0];
            } else {
                Object tail = args[args.length - 1];
                if (tail instanceof Integer) {
                    validFlag = ((Integer) tail).intValue();
                    if (args.length == 2) {
                        payload = args[0];
                    } else {
                        Object[] multi = new Object[args.length - 1];
                        System.arraycopy(args, 0, multi, 0, args.length - 1);
                        payload = multi;
                    }
                } else {
                    payload = args;
                }
            }

            CallbackRecord cb = (CallbackRecord) rec.callbacks.get(methodName);
            if (cb == null) {
                cb = new CallbackRecord(methodName);
                rec.callbacks.put(methodName, cb);
            }
            cb.count++;
            cb.lastPayload = payload;
            cb.lastValidFlag = validFlag;
            cb.lastTs = now;
            if (validFlag == 1 || validFlag == -1) {
                if (!cb.hasValid) rec.validCallbackCount++;
                cb.hasValid = true;
                cb.validPayload = payload;
                cb.validFlag = validFlag;
                cb.validTs = now;
            }
        }
    }

    private static ServiceRecord getOrCreateRecordLocked(String key) {
        ServiceRecord rec = (ServiceRecord) SERVICE_RECORDS.get(key);
        if (rec == null) {
            rec = new ServiceRecord(key);
            SERVICE_RECORDS.put(key, rec);
        }
        return rec;
    }

    /**
     * 按需触发一次全车只读体检，并返回格式化清晰的 JSON（同时原子镜像写入 probeOutputPath）。
     */
    static String runProbe(ClimateController ctrl, int waitMs, boolean keepTemp, boolean useCache, boolean compact) {
        if (useCache && lastJsonCache != null && lastJsonCache.length() > 0) {
            return lastJsonCache;
        }
        if (useCache && probeOutputPath != null) {
            String fromDisk = readTextQuiet(probeOutputPath);
            if (fromDisk != null && fromDisk.length() > 2) {
                lastJsonCache = fromDisk;
                return fromDisk;
            }
        }

        int clampedWait = waitMs;
        if (clampedWait < 0) clampedWait = 0;
        if (clampedWait > MAX_WAIT_MS) clampedWait = MAX_WAIT_MS;

        synchronized (PROBE_LOCK) {
            long startMs = System.currentTimeMillis();

            // 1. 收集现有核心服务绑定快照
            Hashtable sharedMap = new Hashtable();
            if (ctrl != null) {
                try {
                    SharedBinding ac = ctrl.getAirconBindingSnapshot();
                    if (ac != null && ac.key != null) sharedMap.put(ac.key, ac);
                } catch (Throwable ignored) {}
                try {
                    VehicleExtController ext = ctrl.getExtController();
                    if (ext != null) {
                        SharedBinding[] exts = ext.getExtBindingSnapshots();
                        if (exts != null) {
                            for (int i = 0; i < exts.length; i++) {
                                if (exts[i] != null && exts[i].key != null) {
                                    sharedMap.put(exts[i].key, exts[i]);
                                }
                            }
                        }
                    }
                } catch (Throwable ignored) {}
            }

            // 2. 逐服务绑定与订阅（单个服务失败完全隔离）
            Object dsiProxy = getDsiProxyQuiet();
            Vector tempHandles = new Vector();
            for (int i = 0; i < SERVICE_SPECS.length; i++) {
                ServiceSpec spec = SERVICE_SPECS[i];
                try {
                    SharedBinding sb = (SharedBinding) sharedMap.get(spec.key);
                    if (sb != null && sb.svc != null && sb.svcCls != null && sb.listener != null) {
                        bindSharedExtra(spec, sb, tempHandles);
                    } else {
                        TempProbeHandle h = bindTempService(spec, dsiProxy);
                        if (h != null) tempHandles.addElement(h);
                    }
                } catch (Throwable t) {
                    synchronized (DATA_LOCK) {
                        ServiceRecord rec = getOrCreateRecordLocked(spec.key);
                        rec.bound = false;
                        rec.bindError = formatThrowable(t);
                    }
                }
            }

            // 3. 短暂等待各 ECU 异步推送初始状态（不持有 DATA_LOCK 或任何控制锁）
            if (clampedWait > 0) {
                try { Thread.sleep(clampedWait); } catch (InterruptedException ignored) {}
            }

            // 4. 释放临时探针服务订阅（除非显式 keep=1），防止后台长驻流量
            if (!keepTemp) {
                for (int i = 0; i < tempHandles.size(); i++) {
                    TempProbeHandle h = (TempProbeHandle) tempHandles.elementAt(i);
                    clearSubQuiet(h.svc, h.svcCls, h.attrs, h.listener);
                }
            }

            long endMs = System.currentTimeMillis();
            long durationMs = endMs - startMs;
            lastProbeTs = endMs;

            // 5. 在短临界区内浅拷贝每个 ServiceRecord 的回调引用，释放锁后再反射序列化 JSON
            ServiceSnapshot[] snapshots = snapshotAllServices();
            boolean[] dumpOk = new boolean[] { false };
            String json = formatProbeJson(snapshots, endMs, clampedWait, durationMs, compact, dumpOk);

            // 6. 原子镜像写盘 /tmp/vw_all_vo_probe.json
            boolean written = writeAtomicText(probeOutputPath, json);
            if (written != dumpOk[0]) {
                // 回写实际落盘状态（仅当未写入成功时刷新字段值；常见情况写前即预计写入，写后同步再补一次最准确）
                if (!written) {
                    json = formatProbeJsonWithWrittenFlag(snapshots, endMs, clampedWait, durationMs, compact, false);
                }
            }
            lastJsonCache = json;
            return json;
        }
    }

    private static void bindSharedExtra(ServiceSpec spec, SharedBinding sb, Vector tempHandles) {
        int[] allWant = collectProbeAttrs(sb.svcCls, spec);
        int[] extra = subtractAttrs(allWant, sb.coreAttrs);
        synchronized (DATA_LOCK) {
            ServiceRecord rec = getOrCreateRecordLocked(spec.key);
            rec.iface = sb.svcCls.getName();
            rec.mode = "shared_core";
            rec.bound = true;
            rec.bindError = null;
            rec.subscribedAttrs = (sb.coreAttrs != null ? sb.coreAttrs.length : 0) + extra.length;
        }
        if (extra.length > 0) {
            subscribeAttrsSafe(sb.svc, sb.svcCls, extra, sb.listener);
            // Only the tire display and oil level are permanent. In particular,
            // VIN and unrelated comfort attributes must remain probe-only.
            if ("DSICarComfort".equals(spec.key) || "DSICarVehicleStates".equals(spec.key)) {
                tempHandles.addElement(new TempProbeHandle(spec.key, sb.svc, sb.svcCls, sb.listener, extra));
            }
        }
    }

    private static TempProbeHandle bindTempService(ServiceSpec spec, Object dsiProxy) {
        if (dsiProxy == null) {
            synchronized (DATA_LOCK) {
                ServiceRecord rec = getOrCreateRecordLocked(spec.key);
                rec.iface = spec.svcNames[0];
                rec.mode = "probe_temp";
                rec.bound = false;
                rec.bindError = "DSIProxy unavailable";
            }
            return null;
        }

        Throwable lastErr = null;
        for (int k = 0; k < spec.svcNames.length; k++) {
            String sName = spec.svcNames[k];
            String lName = spec.lsnNames[k];
            try {
                Class sc = Class.forName(sName);
                Class lc = Class.forName(lName);
                Object svc = invokeGetService(dsiProxy, sc);
                if (svc == null) {
                    lastErr = new NullPointerException("getService returned null for " + sName);
                    continue;
                }
                int[] attrs = collectProbeAttrs(sc, spec);
                DSIListener lsn = makeProbeListener(spec.key, lc);
                if (attrs.length > 0) {
                    subscribeAttrsSafe(svc, sc, attrs, lsn);
                }
                synchronized (DATA_LOCK) {
                    ServiceRecord rec = getOrCreateRecordLocked(spec.key);
                    rec.iface = sName;
                    rec.mode = "probe_temp";
                    rec.bound = true;
                    rec.subscribedAttrs = attrs.length;
                    rec.bindError = null;
                }
                return new TempProbeHandle(spec.key, svc, sc, lsn, attrs);
            } catch (Throwable t) {
                lastErr = t;
            }
        }

        synchronized (DATA_LOCK) {
            ServiceRecord rec = getOrCreateRecordLocked(spec.key);
            if (rec.iface == null) rec.iface = spec.svcNames[0];
            rec.mode = "probe_temp";
            rec.bound = false;
            rec.bindError = (lastErr != null) ? formatThrowable(lastErr) : "service not available";
        }
        return null;
    }

    private static String formatThrowable(Throwable t) {
        if (t == null) return null;
        if (t instanceof java.lang.reflect.InvocationTargetException) {
            Throwable target = ((java.lang.reflect.InvocationTargetException) t).getTargetException();
            if (target != null) return String.valueOf(target);
        }
        return String.valueOf(t);
    }

    private static DSIListener makeProbeListener(final String svcKey, Class lc) {
        ClassLoader cl = lc.getClassLoader();
        if (cl == null) cl = Thread.currentThread().getContextClassLoader();
        if (cl == null) cl = ClassLoader.getSystemClassLoader();
        return (DSIListener) Proxy.newProxyInstance(cl, new Class[] { lc }, new InvocationHandler() {
            public Object invoke(Object proxy, Method m, Object[] args) throws Throwable {
                String name = m.getName();
                if ("equals".equals(name)) return (args != null && args.length == 1 && proxy == args[0]) ? Boolean.TRUE : Boolean.FALSE;
                if ("hashCode".equals(name)) return new Integer(System.identityHashCode(proxy));
                if ("toString".equals(name)) return "vwvc.ProbeListener[" + svcKey + "]";
                if (args == null || args.length == 0) return null;
                try {
                    recordCallbackInternal(svcKey, name, args);
                } catch (Throwable ignored) {}
                return null;
            }
        });
    }

    private static int[] collectProbeAttrs(Class sc, ServiceSpec spec) {
        int[] buf = new int[256];
        int n = 0;

        // 1) 显式指定的属性列表
        if (spec.explicitAttrs != null) {
            for (int i = 0; i < spec.explicitAttrs.length; i++) {
                int id = getStaticInt(sc, spec.explicitAttrs[i], -1);
                if (id > 0) n = addUniqueInt(buf, n, id);
            }
        }

        // 2) 自动反射补充接口上的所有 VIEWOPTION / CONFIG（非 LIST/UPDATEINFO/TOTALNUMBER）属性
        if (spec.autoScanViewOptions) {
            try {
                Field[] fs = sc.getFields();
                for (int i = 0; i < fs.length; i++) {
                    if (!Modifier.isStatic(fs[i].getModifiers()) || fs[i].getType() != Integer.TYPE) continue;
                    String fn = fs[i].getName();
                    if (!fn.startsWith("ATTR_")) continue;
                    if (fn.indexOf("LIST") >= 0 || fn.indexOf("UPDATEINFO") >= 0 || fn.indexOf("TOTALNUMBER") >= 0) continue;
                    if (fn.indexOf("VIEWOPTION") >= 0 || fn.indexOf("CONFIG") >= 0) {
                        try {
                            int id = fs[i].getInt(null);
                            if (id > 0) n = addUniqueInt(buf, n, id);
                        } catch (Throwable ignored) {}
                    }
                }
            } catch (Throwable ignored) {}
        }

        int[] out = new int[n];
        System.arraycopy(buf, 0, out, 0, n);
        return out;
    }

    private static int addUniqueInt(int[] buf, int n, int val) {
        if (n >= buf.length) return n;
        for (int i = 0; i < n; i++) {
            if (buf[i] == val) return n;
        }
        buf[n] = val;
        return n + 1;
    }

    private static int[] subtractAttrs(int[] all, int[] core) {
        if (all == null || all.length == 0) return new int[0];
        if (core == null || core.length == 0) return all;
        int[] tmp = new int[all.length];
        int n = 0;
        for (int i = 0; i < all.length; i++) {
            boolean found = false;
            for (int j = 0; j < core.length; j++) {
                if (all[i] == core[j]) { found = true; break; }
            }
            if (!found) tmp[n++] = all[i];
        }
        int[] out = new int[n];
        System.arraycopy(tmp, 0, out, 0, n);
        return out;
    }

    /* ======================== 内存快照与 JSON 通用反射序列化 ======================== */

    private static final class ServiceSnapshot {
        final String key;
        final String iface;
        final String mode;
        final boolean bound;
        final int subscribedAttrs;
        final int callbackCount;
        final int validCallbackCount;
        final String bindError;
        final String[] asyncExceptions;
        final CallbackSnapshot[] callbacks;

        ServiceSnapshot(String key, String iface, String mode, boolean bound, int subscribedAttrs,
                        int callbackCount, int validCallbackCount, String bindError,
                        String[] asyncExceptions, CallbackSnapshot[] callbacks) {
            this.key = key;
            this.iface = iface;
            this.mode = mode;
            this.bound = bound;
            this.subscribedAttrs = subscribedAttrs;
            this.callbackCount = callbackCount;
            this.validCallbackCount = validCallbackCount;
            this.bindError = bindError;
            this.asyncExceptions = asyncExceptions;
            this.callbacks = callbacks;
        }
    }

    private static final class CallbackSnapshot {
        final String methodName;
        final int count;
        final boolean hasValid;
        final Object validPayload;
        final int validFlag;
        final Object lastPayload;
        final int lastValidFlag;

        CallbackSnapshot(String methodName, int count, boolean hasValid, Object validPayload,
                         int validFlag, Object lastPayload, int lastValidFlag) {
            this.methodName = methodName;
            this.count = count;
            this.hasValid = hasValid;
            this.validPayload = validPayload;
            this.validFlag = validFlag;
            this.lastPayload = lastPayload;
            this.lastValidFlag = lastValidFlag;
        }
    }

    private static ServiceSnapshot[] snapshotAllServices() {
        ServiceSnapshot[] out = new ServiceSnapshot[SERVICE_SPECS.length];
        synchronized (DATA_LOCK) {
            for (int i = 0; i < SERVICE_SPECS.length; i++) {
                ServiceSpec spec = SERVICE_SPECS[i];
                ServiceRecord rec = getOrCreateRecordLocked(spec.key);
                String[] exArr = new String[rec.asyncExceptions.size()];
                for (int e = 0; e < exArr.length; e++) {
                    exArr[e] = (String) rec.asyncExceptions.elementAt(e);
                }
                int cbSize = rec.callbacks.size();
                String[] cbNames = new String[cbSize];
                int idx = 0;
                for (Enumeration en = rec.callbacks.keys(); en.hasMoreElements();) {
                    cbNames[idx++] = (String) en.nextElement();
                }
                sortStrings(cbNames);
                CallbackSnapshot[] cbSnaps = new CallbackSnapshot[cbSize];
                for (int c = 0; c < cbSize; c++) {
                    CallbackRecord cr = (CallbackRecord) rec.callbacks.get(cbNames[c]);
                    cbSnaps[c] = new CallbackSnapshot(
                        cr.methodName, cr.count, cr.hasValid, cr.validPayload,
                        cr.validFlag, cr.lastPayload, cr.lastValidFlag
                    );
                }
                out[i] = new ServiceSnapshot(
                    rec.key,
                    rec.iface != null ? rec.iface : spec.svcNames[0],
                    rec.mode,
                    rec.bound,
                    rec.subscribedAttrs,
                    rec.callbackCount,
                    rec.validCallbackCount,
                    rec.bindError,
                    exArr,
                    cbSnaps
                );
            }
        }
        return out;
    }

    private static String formatProbeJson(ServiceSnapshot[] snaps, long ts, int waitMs, long durationMs,
                                          boolean compact, boolean[] dumpHintOut) {
        if (dumpHintOut != null && dumpHintOut.length > 0) {
            dumpHintOut[0] = (probeOutputPath != null && probeOutputPath.length() > 0);
        }
        return formatProbeJsonWithWrittenFlag(snaps, ts, waitMs, durationMs, compact,
            (probeOutputPath != null && probeOutputPath.length() > 0));
    }

    private static String formatProbeJsonWithWrittenFlag(ServiceSnapshot[] snaps, long ts, int waitMs,
                                                          long durationMs, boolean compact, boolean dumpWritten) {
        ProbeSummary summary = buildSummary(snaps);

        int boundCnt = 0;
        int cbSvcCnt = 0;
        int totalCbCnt = 0;
        for (int i = 0; i < snaps.length; i++) {
            if (snaps[i].bound) boundCnt++;
            if (snaps[i].callbackCount > 0) cbSvcCnt++;
            totalCbCnt += snaps[i].callbackCount;
        }

        StringBuffer sb = new StringBuffer(32768);
        String nl = compact ? "" : "\n";
        String sp = compact ? "" : " ";

        sb.append("{").append(nl);
        appendIndent(sb, 1, compact); sb.append("\"probeVersion\":").append(sp).append("\"v1.0-readonly\",").append(nl);
        appendIndent(sb, 1, compact); sb.append("\"ts\":").append(sp).append(ts).append(",").append(nl);
        appendIndent(sb, 1, compact); sb.append("\"waitMs\":").append(sp).append(waitMs).append(",").append(nl);
        appendIndent(sb, 1, compact); sb.append("\"durationMs\":").append(sp).append(durationMs).append(",").append(nl);
        appendIndent(sb, 1, compact); sb.append("\"dumpPath\":").append(sp).append("\"").append(escapeJson(probeOutputPath)).append("\",").append(nl);
        appendIndent(sb, 1, compact); sb.append("\"dumpWritten\":").append(sp).append(dumpWritten).append(",").append(nl);

        // stats
        appendIndent(sb, 1, compact); sb.append("\"stats\":").append(sp).append("{").append(nl);
        appendIndent(sb, 2, compact); sb.append("\"totalServices\":").append(sp).append(snaps.length).append(",").append(nl);
        appendIndent(sb, 2, compact); sb.append("\"boundServices\":").append(sp).append(boundCnt).append(",").append(nl);
        appendIndent(sb, 2, compact); sb.append("\"missingServices\":").append(sp).append(snaps.length - boundCnt).append(",").append(nl);
        appendIndent(sb, 2, compact); sb.append("\"servicesWithCallbacks\":").append(sp).append(cbSvcCnt).append(",").append(nl);
        appendIndent(sb, 2, compact); sb.append("\"totalCallbacksReceived\":").append(sp).append(totalCbCnt).append(",").append(nl);
        appendIndent(sb, 2, compact); sb.append("\"equippedViewOptionCount\":").append(sp).append(summary.equipped.size()).append(",").append(nl);
        appendIndent(sb, 2, compact); sb.append("\"notExistingViewOptionCount\":").append(sp).append(summary.notExisting.size()).append(",").append(nl);
        appendIndent(sb, 2, compact); sb.append("\"configurationCount\":").append(sp).append(summary.configs.size()).append(nl);
        appendIndent(sb, 1, compact); sb.append("},").append(nl);

        // summary
        appendIndent(sb, 1, compact); sb.append("\"summary\":").append(sp).append("{").append(nl);

        // summary.equipped
        appendIndent(sb, 2, compact); sb.append("\"equipped\":").append(sp).append("{");
        String[] eqKeys = sortedKeys(summary.equipped);
        if (eqKeys.length > 0) sb.append(nl);
        for (int i = 0; i < eqKeys.length; i++) {
            appendIndent(sb, 3, compact);
            sb.append("\"").append(escapeJson(eqKeys[i])).append("\":").append(sp);
            appendCarViewOptionJson(sb, summary.equipped.get(eqKeys[i]));
            if (i + 1 < eqKeys.length) sb.append(",");
            sb.append(nl);
        }
        if (eqKeys.length > 0) appendIndent(sb, 2, compact);
        sb.append("},").append(nl);

        // summary.otherStateViewOptions (如有非 0/1/2 的异常 state)
        appendIndent(sb, 2, compact); sb.append("\"otherStateViewOptions\":").append(sp).append("{");
        String[] othKeys = sortedKeys(summary.otherVo);
        if (othKeys.length > 0) sb.append(nl);
        for (int i = 0; i < othKeys.length; i++) {
            appendIndent(sb, 3, compact);
            sb.append("\"").append(escapeJson(othKeys[i])).append("\":").append(sp);
            appendCarViewOptionJson(sb, summary.otherVo.get(othKeys[i]));
            if (i + 1 < othKeys.length) sb.append(",");
            sb.append(nl);
        }
        if (othKeys.length > 0) appendIndent(sb, 2, compact);
        sb.append("},").append(nl);

        // summary.notExistingCountByService
        appendIndent(sb, 2, compact); sb.append("\"notExistingCountByService\":").append(sp).append("{");
        String[] neSvcKeys = sortedKeys(summary.notExistingBySvc);
        if (neSvcKeys.length > 0) sb.append(nl);
        for (int i = 0; i < neSvcKeys.length; i++) {
            appendIndent(sb, 3, compact);
            sb.append("\"").append(escapeJson(neSvcKeys[i])).append("\":").append(sp)
              .append(summary.notExistingBySvc.get(neSvcKeys[i]));
            if (i + 1 < neSvcKeys.length) sb.append(",");
            sb.append(nl);
        }
        if (neSvcKeys.length > 0) appendIndent(sb, 2, compact);
        sb.append("},").append(nl);

        // summary.notExisting
        String[] nePaths = new String[summary.notExisting.size()];
        for (int i = 0; i < nePaths.length; i++) nePaths[i] = (String) summary.notExisting.elementAt(i);
        sortStrings(nePaths);
        appendIndent(sb, 2, compact); sb.append("\"notExisting\":").append(sp).append("[");
        if (nePaths.length > 0) sb.append(nl);
        for (int i = 0; i < nePaths.length; i++) {
            appendIndent(sb, 3, compact);
            sb.append("\"").append(escapeJson(nePaths[i])).append("\"");
            if (i + 1 < nePaths.length) sb.append(",");
            sb.append(nl);
        }
        if (nePaths.length > 0) appendIndent(sb, 2, compact);
        sb.append("],").append(nl);

        // summary.configurations
        appendIndent(sb, 2, compact); sb.append("\"configurations\":").append(sp).append("{");
        String[] cfgKeys = sortedKeys(summary.configs);
        if (cfgKeys.length > 0) sb.append(nl);
        for (int i = 0; i < cfgKeys.length; i++) {
            appendIndent(sb, 3, compact);
            sb.append("\"").append(escapeJson(cfgKeys[i])).append("\":").append(sp);
            Vector stack = new Vector();
            dumpValueJson(sb, summary.configs.get(cfgKeys[i]), 3, compact, stack);
            if (i + 1 < cfgKeys.length) sb.append(",");
            sb.append(nl);
        }
        if (cfgKeys.length > 0) appendIndent(sb, 2, compact);
        sb.append("}").append(nl);
        appendIndent(sb, 1, compact); sb.append("},").append(nl);

        // services
        appendIndent(sb, 1, compact); sb.append("\"services\":").append(sp).append("{").append(nl);
        for (int i = 0; i < snaps.length; i++) {
            ServiceSnapshot s = snaps[i];
            appendIndent(sb, 2, compact);
            sb.append("\"").append(escapeJson(s.key)).append("\":").append(sp).append("{").append(nl);
            appendIndent(sb, 3, compact); sb.append("\"iface\":").append(sp).append("\"").append(escapeJson(s.iface)).append("\",").append(nl);
            appendIndent(sb, 3, compact); sb.append("\"mode\":").append(sp).append("\"").append(escapeJson(s.mode)).append("\",").append(nl);
            appendIndent(sb, 3, compact); sb.append("\"bound\":").append(sp).append(s.bound).append(",").append(nl);
            appendIndent(sb, 3, compact); sb.append("\"subscribedAttrs\":").append(sp).append(s.subscribedAttrs).append(",").append(nl);
            appendIndent(sb, 3, compact); sb.append("\"callbackCount\":").append(sp).append(s.callbackCount).append(",").append(nl);
            appendIndent(sb, 3, compact); sb.append("\"validCallbackCount\":").append(sp).append(s.validCallbackCount).append(",").append(nl);
            appendIndent(sb, 3, compact); sb.append("\"bindError\":").append(sp);
            if (s.bindError == null) sb.append("null");
            else sb.append("\"").append(escapeJson(s.bindError)).append("\"");
            sb.append(",").append(nl);

            // asyncExceptions
            appendIndent(sb, 3, compact); sb.append("\"asyncExceptions\":").append(sp).append("[");
            for (int e = 0; e < s.asyncExceptions.length; e++) {
                if (e > 0) sb.append(",").append(sp);
                sb.append("\"").append(escapeJson(s.asyncExceptions[e])).append("\"");
            }
            sb.append("],").append(nl);

            // callbacks
            appendIndent(sb, 3, compact); sb.append("\"callbacks\":").append(sp).append("{");
            if (s.callbacks.length > 0) sb.append(nl);
            for (int c = 0; c < s.callbacks.length; c++) {
                CallbackSnapshot cb = s.callbacks[c];
                appendIndent(sb, 4, compact);
                sb.append("\"").append(escapeJson(cb.methodName)).append("\":").append(sp).append("{").append(nl);

                Object chosenVal = cb.hasValid ? cb.validPayload : cb.lastPayload;
                int chosenFlag = cb.hasValid ? cb.validFlag : cb.lastValidFlag;
                boolean hasMismatch = cb.hasValid && (cb.lastValidFlag != cb.validFlag);

                appendIndent(sb, 5, compact); sb.append("\"valid\":").append(sp).append(chosenFlag).append(",").append(nl);
                if (hasMismatch) {
                    appendIndent(sb, 5, compact); sb.append("\"lastValid\":").append(sp).append(cb.lastValidFlag).append(",").append(nl);
                }
                appendIndent(sb, 5, compact); sb.append("\"count\":").append(sp).append(cb.count).append(",").append(nl);
                appendIndent(sb, 5, compact); sb.append("\"value\":").append(sp);
                dumpValueJson(sb, chosenVal, 5, compact, new Vector());
                if (hasMismatch) {
                    sb.append(",").append(nl);
                    appendIndent(sb, 5, compact); sb.append("\"lastValue\":").append(sp);
                    dumpValueJson(sb, cb.lastPayload, 5, compact, new Vector());
                    sb.append(nl);
                } else {
                    sb.append(nl);
                }
                appendIndent(sb, 4, compact); sb.append("}");
                if (c + 1 < s.callbacks.length) sb.append(",");
                sb.append(nl);
            }
            if (s.callbacks.length > 0) appendIndent(sb, 3, compact);
            sb.append("}").append(nl);

            appendIndent(sb, 2, compact); sb.append("}");
            if (i + 1 < snaps.length) sb.append(",");
            sb.append(nl);
        }
        appendIndent(sb, 1, compact); sb.append("}").append(nl);
        sb.append("}").append(nl);
        return sb.toString();
    }

    private static ProbeSummary buildSummary(ServiceSnapshot[] snaps) {
        ProbeSummary sum = new ProbeSummary();
        for (int i = 0; i < snaps.length; i++) {
            ServiceSnapshot s = snaps[i];
            for (int c = 0; c < s.callbacks.length; c++) {
                CallbackSnapshot cb = s.callbacks[c];
                if (!cb.hasValid || cb.validPayload == null) continue;
                String basePath = s.key + "." + cb.methodName;
                Vector visited = new Vector();
                collectSummaryNodes(s.key, basePath, cb.validPayload, 0, visited, sum);
            }
        }
        return sum;
    }

    private static void collectSummaryNodes(String svcKey, String path, Object obj, int depth,
                                            Vector visited, ProbeSummary sum) {
        if (obj == null || depth > MAX_DUMP_DEPTH) return;
        Class cls = obj.getClass();
        if (isPrimitiveOrString(cls)) return;
        if (containsIdentity(visited, obj)) return;

        if (isCarViewOptionObj(obj)) {
            int st = readIntFieldSafe(obj, "state", -999);
            if (st == 1 || st == 2) {
                sum.equipped.put(path, obj);
            } else if (st == 0) {
                sum.notExisting.addElement(path);
                Integer prev = (Integer) sum.notExistingBySvc.get(svcKey);
                sum.notExistingBySvc.put(svcKey, new Integer((prev != null ? prev.intValue() : 0) + 1));
            } else {
                sum.otherVo.put(path, obj);
            }
            return;
        }

        visited.addElement(obj);
        try {
            if (cls.isArray()) {
                int len = Array.getLength(obj);
                int lim = len < MAX_ARRAY_LEN ? len : MAX_ARRAY_LEN;
                for (int i = 0; i < lim; i++) {
                    Object elem = Array.get(obj, i);
                    if (elem != null && !isPrimitiveOrString(elem.getClass())) {
                        collectSummaryNodes(svcKey, path + "[" + i + "]", elem, depth + 1, visited, sum);
                    }
                }
                return;
            }

            Field[] fs = collectInstanceFields(cls);
            for (int i = 0; i < fs.length; i++) {
                Object val = readFieldValQuiet(fs[i], obj);
                if (val == null) continue;
                Class vc = val.getClass();
                if (isPrimitiveOrString(vc)) continue;
                String fn = fs[i].getName();
                String subPath = path + "." + fn;
                if (isConfigField(fn, vc)) {
                    sum.configs.put(subPath, val);
                }
                collectSummaryNodes(svcKey, subPath, val, depth + 1, visited, sum);
            }
        } finally {
            visited.removeElementAt(visited.size() - 1);
        }
    }

    private static boolean isConfigField(String fieldName, Class fieldValClass) {
        if (fieldValClass == null || isPrimitiveOrString(fieldValClass) || fieldValClass.isArray()) return false;
        String lowerName = fieldName.toLowerCase();
        String clsName = fieldValClass.getName();
        return "configuration".equals(lowerName)
            || lowerName.endsWith("config")
            || lowerName.endsWith("configuration")
            || clsName.endsWith("Configuration")
            || clsName.endsWith("Config");
    }

    private static void dumpValueJson(StringBuffer sb, Object val, int indent, boolean compact, Vector visited) {
        if (val == null) {
            sb.append("null");
            return;
        }
        Class cls = val.getClass();
        if (val instanceof Boolean) {
            sb.append(((Boolean) val).booleanValue() ? "true" : "false");
            return;
        }
        if (val instanceof Byte || val instanceof Short || val instanceof Integer || val instanceof Long) {
            sb.append(String.valueOf(val));
            return;
        }
        if (val instanceof Float) {
            float fv = ((Float) val).floatValue();
            if (Float.isNaN(fv) || Float.isInfinite(fv)) sb.append("null");
            else sb.append(String.valueOf(fv));
            return;
        }
        if (val instanceof Double) {
            double dv = ((Double) val).doubleValue();
            if (Double.isNaN(dv) || Double.isInfinite(dv)) sb.append("null");
            else sb.append(String.valueOf(dv));
            return;
        }
        if (val instanceof Character) {
            sb.append("\"").append(escapeJson(String.valueOf(val))).append("\"");
            return;
        }
        if (val instanceof String) {
            sb.append("\"").append(escapeJson((String) val)).append("\"");
            return;
        }
        if (isCarViewOptionObj(val)) {
            appendCarViewOptionJson(sb, val);
            return;
        }
        if (visited.size() >= MAX_DUMP_DEPTH) {
            sb.append("\"<max_depth:").append(escapeJson(cls.getName())).append(">\"");
            return;
        }
        if (containsIdentity(visited, val)) {
            sb.append("\"<circular_ref:").append(escapeJson(cls.getName())).append(">\"");
            return;
        }

        visited.addElement(val);
        try {
            String nl = compact ? "" : "\n";
            String sp = compact ? "" : " ";

            if (cls.isArray()) {
                int len = Array.getLength(val);
                if (len == 0) {
                    sb.append("[]");
                    return;
                }
                int lim = len < MAX_ARRAY_LEN ? len : MAX_ARRAY_LEN;
                boolean allScalar = true;
                for (int i = 0; i < lim; i++) {
                    Object el = Array.get(val, i);
                    if (el != null && !isPrimitiveOrString(el.getClass())) {
                        allScalar = false;
                        break;
                    }
                }
                if (allScalar && lim <= 16) {
                    sb.append("[");
                    for (int i = 0; i < lim; i++) {
                        if (i > 0) sb.append(",").append(sp);
                        dumpValueJson(sb, Array.get(val, i), indent + 1, compact, visited);
                    }
                    if (len > lim) {
                        sb.append(",").append(sp).append("\"<truncated:").append(len).append(">\"");
                    }
                    sb.append("]");
                } else {
                    sb.append("[").append(nl);
                    for (int i = 0; i < lim; i++) {
                        appendIndent(sb, indent + 1, compact);
                        dumpValueJson(sb, Array.get(val, i), indent + 1, compact, visited);
                        if (i + 1 < lim || len > lim) sb.append(",");
                        sb.append(nl);
                    }
                    if (len > lim) {
                        appendIndent(sb, indent + 1, compact);
                        sb.append("\"<truncated_total:").append(len).append(">\"").append(nl);
                    }
                    appendIndent(sb, indent, compact);
                    sb.append("]");
                }
                return;
            }

            Field[] fs = collectInstanceFields(cls);
            if (fs.length == 0) {
                sb.append("\"").append(escapeJson(String.valueOf(val))).append("\"");
                return;
            }
            sb.append("{").append(nl);
            for (int i = 0; i < fs.length; i++) {
                Field f = fs[i];
                Object fv = readFieldValQuiet(f, val);
                appendIndent(sb, indent + 1, compact);
                sb.append("\"").append(escapeJson(f.getName())).append("\":").append(sp);
                dumpValueJson(sb, fv, indent + 1, compact, visited);
                if (i + 1 < fs.length) sb.append(",");
                sb.append(nl);
            }
            appendIndent(sb, indent, compact);
            sb.append("}");
        } finally {
            visited.removeElementAt(visited.size() - 1);
        }
    }

    private static boolean isCarViewOptionObj(Object obj) {
        if (obj == null) return false;
        String cn = obj.getClass().getName();
        return "org.dsi.ifc.global.CarViewOption".equals(cn)
            || "org.dsi.ifc.caraircondition.CarViewOption".equals(cn)
            || cn.endsWith(".CarViewOption");
    }

    private static void appendCarViewOptionJson(StringBuffer sb, Object vo) {
        int st = readIntFieldSafe(vo, "state", -1);
        int rsn = readIntFieldSafe(vo, "reason", Integer.MIN_VALUE);
        sb.append("{\"state\":").append(st);
        if (rsn != Integer.MIN_VALUE) {
            sb.append(",\"reason\":").append(rsn);
        }
        sb.append("}");
    }

    private static boolean isPrimitiveOrString(Class cls) {
        if (cls == null) return true;
        if (cls.isPrimitive()) return true;
        return cls == Boolean.class || cls == Byte.class || cls == Short.class
            || cls == Integer.class || cls == Long.class || cls == Float.class
            || cls == Double.class || cls == Character.class || cls == String.class;
    }

    private static boolean containsIdentity(Vector vec, Object obj) {
        for (int i = 0; i < vec.size(); i++) {
            if (vec.elementAt(i) == obj) return true;
        }
        return false;
    }

    private static Field[] collectInstanceFields(Class cls) {
        Vector list = new Vector();
        Hashtable seenNames = new Hashtable();
        Class cur = cls;
        while (cur != null && cur != Object.class) {
            try {
                Field[] dfs = cur.getDeclaredFields();
                for (int i = 0; i < dfs.length; i++) {
                    Field f = dfs[i];
                    if (Modifier.isStatic(f.getModifiers())) continue;
                    String fn = f.getName();
                    if (fn.indexOf('$') >= 0) continue; // 跳过 synthetic 字段
                    if (seenNames.containsKey(fn)) continue;
                    seenNames.put(fn, Boolean.TRUE);
                    try { f.setAccessible(true); } catch (Throwable ignored) {}
                    list.addElement(f);
                }
            } catch (Throwable ignored) {}
            cur = cur.getSuperclass();
        }
        Field[] out = new Field[list.size()];
        for (int i = 0; i < out.length; i++) out[i] = (Field) list.elementAt(i);
        return out;
    }

    private static Object readFieldValQuiet(Field f, Object target) {
        try {
            return f.get(target);
        } catch (Throwable t) {
            // 若某些字段访问受限，回退尝试标准 getter 方法
            String fn = f.getName();
            if (fn != null && fn.length() > 0) {
                String cap = Character.toUpperCase(fn.charAt(0)) + fn.substring(1);
                String[] cands = new String[] { "get" + cap, "is" + cap };
                for (int i = 0; i < cands.length; i++) {
                    try {
                        Method m = target.getClass().getMethod(cands[i], new Class[0]);
                        return m.invoke(target, new Object[0]);
                    } catch (Throwable ignored) {}
                }
            }
            return "<inaccessible>";
        }
    }

    private static int readIntFieldSafe(Object obj, String name, int defVal) {
        if (obj == null) return defVal;
        try {
            Field f;
            try {
                f = obj.getClass().getField(name);
            } catch (NoSuchFieldException e) {
                f = obj.getClass().getDeclaredField(name);
                f.setAccessible(true);
            }
            Object v = f.get(obj);
            if (v instanceof Number) return ((Number) v).intValue();
        } catch (Throwable ignored) {}
        return defVal;
    }

    /* ======================== 底层反射 & IO 工具 ======================== */

    private static Object getDsiProxyQuiet() {
        try {
            Class factoryCls = Class.forName(FACTORY_NAME);
            Object api = factoryCls.getMethod("getDSIProxyAPI", new Class[0]).invoke(null, new Object[0]);
            if (api == null) return null;
            return api.getClass().getMethod("getDSIProxy", new Class[0]).invoke(api, new Object[0]);
        } catch (Throwable ignored) {
            return null;
        }
    }

    private static Object invokeGetService(Object dsiProxy, Class svcCls) throws Exception {
        Method[] ms = dsiProxy.getClass().getMethods();
        for (int i = 0; i < ms.length; i++) {
            if ("getService".equals(ms[i].getName())) {
                Class[] pt = ms[i].getParameterTypes();
                if (pt.length == 2 && !pt[0].isPrimitive() && pt[1] == Class.class) {
                    return ms[i].invoke(dsiProxy, new Object[] { null, svcCls });
                }
            }
        }
        return null;
    }

    private static void subscribeAttrsSafe(Object svc, Class sc, int[] attrs, DSIListener lsn) {
        if (svc == null || sc == null || attrs == null || attrs.length == 0 || lsn == null) return;
        Method mSet = findNotifMethod(sc, "setNotification");
        if (mSet == null) return;
        try {
            mSet.invoke(svc, new Object[] { attrs, lsn });
        } catch (Throwable batchErr) {
            for (int i = 0; i < attrs.length; i++) {
                try { mSet.invoke(svc, new Object[] { new int[] { attrs[i] }, lsn }); } catch (Throwable ignored) {}
            }
        }
    }

    private static void clearSubQuiet(Object svc, Class sc, int[] attrs, DSIListener lsn) {
        try {
            if (svc != null && sc != null && attrs != null && attrs.length > 0 && lsn != null) {
                Method m = findNotifMethod(sc, "clearNotification");
                if (m != null) m.invoke(svc, new Object[] { attrs, lsn });
            }
        } catch (Throwable ignored) {}
    }

    private static Method findNotifMethod(Class cls, String name) {
        Method[] ms = cls.getMethods();
        for (int i = 0; i < ms.length; i++) {
            if (name.equals(ms[i].getName())) {
                Class[] pt = ms[i].getParameterTypes();
                if (pt.length == 2 && pt[0] == int[].class && DSIListener.class.isAssignableFrom(pt[1])) {
                    return ms[i];
                }
            }
        }
        return null;
    }

    private static int getStaticInt(Class cls, String fieldName, int defVal) {
        try {
            Field f = cls.getField(fieldName);
            if (Modifier.isStatic(f.getModifiers()) && f.getType() == Integer.TYPE) {
                return f.getInt(null);
            }
        } catch (Throwable ignored) {}
        return defVal;
    }

    private static boolean writeAtomicText(String path, String text) {
        if (path == null || path.length() == 0 || text == null) return false;
        byte[] data;
        try {
            data = text.getBytes("UTF-8");
        } catch (Throwable t) {
            return false;
        }
        File target = new File(path);
        File tmp = new File(path + ".tmp");
        FileOutputStream fos = null;
        try {
            fos = new FileOutputStream(tmp, false);
            fos.write(data);
            fos.flush();
            fos.close();
            fos = null;
            if (tmp.renameTo(target)) {
                return true;
            }
            try { tmp.delete(); } catch (Throwable ignored) {}
        } catch (Throwable ignored) {
            if (fos != null) { try { fos.close(); } catch (Throwable ignored2) {} fos = null; }
        }
        try {
            fos = new FileOutputStream(target, false);
            fos.write(data);
            fos.flush();
            return true;
        } catch (Throwable ignored) {
            return false;
        } finally {
            if (fos != null) { try { fos.close(); } catch (Throwable ignored) {} }
        }
    }

    private static String readTextQuiet(String path) {
        File f = new File(path);
        if (!f.exists()) return null;
        BufferedReader br = null;
        try {
            br = new BufferedReader(new FileReader(f));
            StringBuffer sb = new StringBuffer(8192);
            String line;
            while ((line = br.readLine()) != null) {
                sb.append(line).append('\n');
            }
            return sb.toString();
        } catch (Throwable ignored) {
            return null;
        } finally {
            if (br != null) { try { br.close(); } catch (Throwable ignored) {} }
        }
    }

    private static void appendIndent(StringBuffer sb, int level, boolean compact) {
        if (compact) return;
        for (int i = 0; i < level; i++) sb.append("  ");
    }

    private static String[] sortedKeys(Hashtable ht) {
        int n = ht.size();
        String[] keys = new String[n];
        int i = 0;
        for (Enumeration en = ht.keys(); en.hasMoreElements();) {
            keys[i++] = (String) en.nextElement();
        }
        sortStrings(keys);
        return keys;
    }

    private static void sortStrings(String[] arr) {
        for (int i = 1; i < arr.length; i++) {
            String key = arr[i];
            int j = i - 1;
            while (j >= 0 && arr[j].compareTo(key) > 0) {
                arr[j + 1] = arr[j];
                j--;
            }
            arr[j + 1] = key;
        }
    }

    static String escapeJson(String s) {
        if (s == null) return "";
        StringBuffer sb = new StringBuffer(s.length() + 8);
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c == '"') sb.append("\\\"");
            else if (c == '\\') sb.append("\\\\");
            else if (c == '\b') sb.append("\\b");
            else if (c == '\f') sb.append("\\f");
            else if (c == '\n') sb.append("\\n");
            else if (c == '\r') sb.append("\\r");
            else if (c == '\t') sb.append("\\t");
            else if (c < 32) {
                sb.append("\\u00");
                final char[] hex = "0123456789abcdef".toCharArray();
                sb.append(hex[(c >> 4) & 0xF]);
                sb.append(hex[c & 0xF]);
            } else {
                sb.append(c);
            }
        }
        return sb.toString();
    }

    // 供测试重置探针内存态
    static void resetForTest() {
        synchronized (DATA_LOCK) {
            SERVICE_RECORDS.clear();
            lastJsonCache = null;
            lastProbeTs = 0L;
        }
    }
}
