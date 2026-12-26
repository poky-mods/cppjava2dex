package com.cj2d.fixtures.core;

import java.util.ArrayList;
import java.util.List;

public class Generics {
    public static class Box<T extends Number> {
        private T value;

        public Box(T value) {
            this.value = value;
        }

        public T get() {
            return value;
        }

        public void set(T value) {
            this.value = value;
        }

        public double doubleValue() {
            return value.doubleValue();
        }
    }

    public static class NumberBox extends Box<Integer> {
        public NumberBox(Integer value) {
            super(value);
        }

        public int intValue() {
            return get().intValue();
        }
    }

    public static <T extends Comparable<? super T>> T max(List<? extends T> items) {
        if (items.isEmpty()) {
            throw new IllegalArgumentException("empty list");
        }
        T best = items.get(0);
        for (T item : items) {
            if (item.compareTo(best) > 0) {
                best = item;
            }
        }
        return best;
    }

    public static List<String> collect(Box<? extends Number> box) {
        List<String> out = new ArrayList<String>();
        out.add(String.valueOf(box.doubleValue()));
        return out;
    }
}
