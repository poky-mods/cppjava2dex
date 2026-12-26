package com.cj2d.fixtures.negative;

public class FinalOverride {
    public static class Parent {
        public final void locked() {}
    }

    public static class Child extends Parent {
        @Override
        public void locked() {}
    }
}
