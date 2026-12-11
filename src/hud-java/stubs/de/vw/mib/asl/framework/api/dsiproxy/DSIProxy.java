package de.vw.mib.asl.framework.api.dsiproxy;

import de.vw.mib.genericevents.Target;
import org.dsi.ifc.base.DSIBase;

public interface DSIProxy {
    DSIBase getService(Target target, Class serviceClass);
}
