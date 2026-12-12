package de.vw.mib.collections.ints;

import java.util.ArrayList;
import java.util.Collection;
import java.util.Collections;
import java.util.HashMap;
import java.util.Iterator;
import java.util.List;
import java.util.Map;

/**
 * 忠实模拟实车 de.vw.mib.collections.ints.IntObjectMultimap：
 *   - get(int) 返回单个元素（非 List），复现 v3 漏扫根因；
 *   - getAll(int) 返回该 key 下的全部元素集合；
 *   - keyIterator() 返回支持 hasNext()/next() 的键迭代器；
 *   - removeValue(int, Object) + put(int, Object) 支持按序替换监听者。
 */
public final class IntObjectMultimap {
    private final Map backingMap = new HashMap();

    public static final class IntIter {
        private final Iterator it;
        IntIter(Iterator it) { this.it = it; }
        public boolean hasNext() { return it.hasNext(); }
        public int next() { return ((Integer) it.next()).intValue(); }
    }

    public synchronized Object put(int key, Object val) {
        Integer k = new Integer(key);
        List lst = (List) backingMap.get(k);
        if (lst == null) {
            lst = new ArrayList();
            backingMap.put(k, lst);
        }
        lst.add(val);
        return val;
    }

    public synchronized Object get(int key) {
        List lst = (List) backingMap.get(new Integer(key));
        return (lst != null && lst.size() > 0) ? lst.get(0) : null;
    }

    public synchronized Collection getAll(int key) {
        List lst = (List) backingMap.get(new Integer(key));
        return (lst != null) ? (Collection) new ArrayList(lst) : (Collection) Collections.EMPTY_LIST;
    }

    public synchronized Object removeValue(int key, Object val) {
        List lst = (List) backingMap.get(new Integer(key));
        if (lst != null) {
            for (int i = 0; i < lst.size(); i++) {
                Object cur = lst.get(i);
                if (cur == val || (cur != null && cur.equals(val))) {
                    return lst.remove(i);
                }
            }
        }
        return null;
    }

    public synchronized IntIter keyIterator() {
        return new IntIter(new ArrayList(backingMap.keySet()).iterator());
    }
}
