package com.cj2d.fixtures.core;

public class Inheritance {
    public static class Base {
        private int state;

        public Base() {
            this(0);
        }

        public Base(int state) {
            this.state = state;
        }

        public int value() {
            return state;
        }

        public String label() {
            return "base:" + value();
        }

        public int overloaded(int a) {
            return a + 1;
        }

        public int overloaded(int a, int b) {
            return a + b;
        }
    }

    public abstract static class AbstractBase extends Base {
        public AbstractBase(int state) {
            super(state);
        }

        public abstract String describe();
    }

    public static class Derived extends AbstractBase implements Comparable<Derived> {
        private final String name;

        public Derived(int state, String name) {
            super(state);
            this.name = name;
        }

        @Override
        public String describe() {
            return "derived:" + name + ":" + super.label();
        }

        @Override
        public int compareTo(Derived other) {
            return Integer.compare(value(), other.value());
        }
    }

    public static String polymorphic(Base b) {
        return b.label() + "/" + b.overloaded(2) + "/" + b.overloaded(2, 3);
    }
}
