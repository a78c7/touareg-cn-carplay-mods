package org.osgi.framework;

public interface BundleContext {
    ServiceReference getServiceReference(String clazz);
    Object getService(ServiceReference reference);
    boolean ungetService(ServiceReference reference);
}
