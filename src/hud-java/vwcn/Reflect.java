/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

import java.lang.reflect.Field;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.lang.reflect.Proxy;
import org.dsi.ifc.base.DSIListener;

/**
 * Java 1.4 统一安全反射与动态 Proxy 辅助工具。
 *
 * 1. 优先从 public 接口/父类解析 Method，根治 J9 下调用非 public 实现类方法触发 IllegalAccessException；
 * 2. 完整覆盖全部 8 种基本类型默认返回值，防止动态 Proxy 收到未拦截回调时返回 null 抛 NPE；
 * 3. 统一处理 equals / hashCode / toString 与 InvocationTargetException 解包。
 */
final class Reflect {
    private static final Class[] EMPTY_SIG = new Class[0];
    private static final Object[] EMPTY_ARGS = new Object[0];
    private static final Class[] NOTIF_SIG = new Class[] { int[].class, DSIListener.class };

    private Reflect() {}

    static ClassLoader classLoaderOf(Class cls) {
        ClassLoader cl = cls != null ? cls.getClassLoader() : null;
        if (cl == null) cl = Thread.currentThread().getContextClassLoader();
        if (cl == null) cl = ClassLoader.getSystemClassLoader();
        return cl;
    }

    static Object newProxy(Class iface, InvocationHandler h) {
        return Proxy.newProxyInstance(classLoaderOf(iface), new Class[] { iface }, h);
    }

    static boolean isObjectMethod(String name) {
        return "equals".equals(name) || "hashCode".equals(name) || "toString".equals(name);
    }

    static Object handleObjectMethod(Object proxy, String name, Object[] args, String tag) {
        if ("equals".equals(name)) {
            return (args != null && args.length == 1 && proxy == args[0]) ? Boolean.TRUE : Boolean.FALSE;
        }
        if ("hashCode".equals(name)) {
            return new Integer(System.identityHashCode(proxy));
        }
        if ("toString".equals(name)) {
            return tag;
        }
        return null;
    }

    /** 为未处理的 Proxy 回调返回安全的类型零值（覆盖全部 8 种基本类型）。 */
    static Object defaultReturn(Method m) {
        Class rt = m.getReturnType();
        if (!rt.isPrimitive() || rt == Void.TYPE) return null;
        if (rt == Boolean.TYPE) return Boolean.FALSE;
        if (rt == Integer.TYPE) return new Integer(0);
        if (rt == Long.TYPE) return new Long(0L);
        if (rt == Short.TYPE) return new Short((short) 0);
        if (rt == Byte.TYPE) return new Byte((byte) 0);
        if (rt == Character.TYPE) return new Character((char) 0);
        if (rt == Float.TYPE) return new Float(0.0f);
        if (rt == Double.TYPE) return new Double(0.0);
        return null;
    }

    /** 透传调用被代理对象方法，并准确解包 InvocationTargetException。 */
    static Object invokeForward(Object target, Method method, Object[] args) throws Throwable {
        try {
            return method.invoke(target, args);
        } catch (InvocationTargetException ite) {
            Throwable cause = ite.getTargetException();
            throw cause != null ? cause : ite;
        }
    }

    /** 查找接口或父类上公开声明的 setNotification / clearNotification 方法。 */
    static Method findNotifMethod(Class cls, String name) {
        if (cls == null) return null;
        try {
            return cls.getMethod(name, NOTIF_SIG);
        } catch (Throwable ig) {}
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

    /** 沿接口链与父类链查找声明类为 public 的同名同签名方法，彻底规避 IllegalAccessException。 */
    static Method findPublicMethod(Class cls, String name, Class[] sig) {
        if (cls == null) return null;
        Class[] params = sig != null ? sig : EMPTY_SIG;
        if (Modifier.isPublic(cls.getModifiers())) {
            try {
                return cls.getMethod(name, params);
            } catch (Throwable ig) {}
        }
        Class c = cls;
        while (c != null) {
            Class[] ifaces = c.getInterfaces();
            for (int i = 0; i < ifaces.length; i++) {
                Method m = findPublicMethod(ifaces[i], name, params);
                if (m != null) return m;
            }
            c = c.getSuperclass();
            if (c != null && Modifier.isPublic(c.getModifiers())) {
                try {
                    return c.getMethod(name, params);
                } catch (Throwable ig) {}
            }
        }
        try {
            Method m = cls.getMethod(name, params);
            m.setAccessible(true);
            return m;
        } catch (Throwable ig) {}
        return null;
    }

    static Object invokeZero(Object target, String methodName) {
        if (target == null) return null;
        try {
            Method m = findPublicMethod(target.getClass(), methodName, EMPTY_SIG);
            if (m != null) return m.invoke(target, EMPTY_ARGS);
        } catch (Throwable ig) {}
        return null;
    }

    static Field findField(Class cls, String name) {
        if (cls == null || name == null) return null;
        try {
            return cls.getField(name);
        } catch (Throwable ig) {}
        return null;
    }

    static Object readMember(Object obj, String fieldName) {
        if (obj == null || fieldName == null || fieldName.length() == 0) return null;
        Class cls = obj.getClass();
        try {
            return cls.getField(fieldName).get(obj);
        } catch (Throwable ig) {}
        try {
            String getter = "get" + Character.toUpperCase(fieldName.charAt(0)) + fieldName.substring(1);
            Method m = findPublicMethod(cls, getter, EMPTY_SIG);
            if (m != null) return m.invoke(obj, EMPTY_ARGS);
        } catch (Throwable ig) {}
        try {
            String isGetter = "is" + Character.toUpperCase(fieldName.charAt(0)) + fieldName.substring(1);
            Method m = findPublicMethod(cls, isGetter, EMPTY_SIG);
            if (m != null) return m.invoke(obj, EMPTY_ARGS);
        } catch (Throwable ig) {}
        return null;
    }

    static int readInt(Object obj, String name, int defVal) {
        Object v = readMember(obj, name);
        if (v instanceof Number) return ((Number) v).intValue();
        if (v instanceof Boolean) return ((Boolean) v).booleanValue() ? 1 : 0;
        return defVal;
    }

    static int readFlag(Object obj, String name) {
        Object v = readMember(obj, name);
        if (v instanceof Boolean) return ((Boolean) v).booleanValue() ? 1 : 0;
        if (v instanceof Number) return ((Number) v).intValue() != 0 ? 1 : 0;
        return -1;
    }

    static int readViewOptState(Object vo, String fieldName) {
        Object opt = readMember(vo, fieldName);
        if (opt == null) return -1;
        return readInt(opt, "state", -1);
    }

    /** 按名动态解析常量字段（大小写精确优先，其次大小写不敏感兜底）。 */
    static int resolveIntConst(Class cls, String fieldName, int defVal) {
        if (cls == null || fieldName == null) return defVal;
        try {
            return cls.getField(fieldName).getInt(null);
        } catch (Throwable ig) {}
        try {
            Field[] fs = cls.getFields();
            for (int i = 0; i < fs.length; i++) {
                if (fs[i].getType() == Integer.TYPE && fieldName.equalsIgnoreCase(fs[i].getName())) {
                    return fs[i].getInt(null);
                }
            }
        } catch (Throwable ig) {}
        return defVal;
    }
}
