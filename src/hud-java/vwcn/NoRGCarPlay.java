/*
 * SPDX-License-Identifier: LicenseRef-PolyForm-Noncommercial-1.0.0
 * Copyright (c) 2026 a78c7 (https://github.com/a78c7/touareg-cn-carplay-mods)
 * Licensed under PolyForm Noncommercial 1.0.0 + LICENSE.ADDITIONAL-TERMS.md (https://github.com/a78c7/touareg-cn-carplay-mods).
 */
package vwcn;

import java.io.File;
import java.lang.reflect.InvocationHandler;
import java.lang.reflect.Method;

/**
 * 动态代理包装 BAP CarPlayService（消除 28 个原厂方法与数据类编译期桩依赖）。
 *
 * 当 /tmp/vwcn_noRG 存在时让 isCarPlayRouteGuidanceActive() 返回 false，
 * 防止原厂 NavSD InfoStates 发送状态 6（“导航已在移动设备上激活”）覆盖自定义导航箭头。
 */
final class NoRGCarPlay implements InvocationHandler {
    static final File FLAG = new File("/tmp/vwcn_noRG");
    final Object delegate;

    private NoRGCarPlay(Object delegate) {
        this.delegate = delegate;
    }

    static Object wrap(Object delegate, Class cpServiceIface) {
        return Reflect.newProxy(cpServiceIface, new NoRGCarPlay(delegate));
    }

    public Object invoke(Object proxy, Method method, Object[] args) throws Throwable {
        String name = method.getName();
        if (Reflect.isObjectMethod(name)) {
            return Reflect.handleObjectMethod(proxy, name, args, "vwcn.NoRGCarPlay[" + delegate + "]");
        }
        if ("isCarPlayRouteGuidanceActive".equals(name) && FLAG.exists()) {
            return Boolean.FALSE;
        }
        return Reflect.invokeForward(delegate, method, args);
    }
}
