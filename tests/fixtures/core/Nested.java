package com.cj2d.fixtures.core;

public class Nested {
    private int outerValue = 41;

    public static class StaticNested {
        private final int value;

        public StaticNested(int value) {
            this.value = value;
        }

        public int value() {
            return value;
        }
    }

    public class Inner {
        public int readOuter() {
            return outerValue + 1;
        }

        public void writeOuter(int v) {
            outerValue = v;
        }
    }

    public Runnable anonymous() {
        return new Runnable() {
            @Override
            public void run() {
                outerValue++;
            }
        };
    }

    public int drive() {
        Runnable r = anonymous();
        r.run();
        Inner inner = new Inner();
        return inner.readOuter() + new StaticNested(1).value();
    }
}
