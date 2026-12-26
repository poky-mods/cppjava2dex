package com.cj2d.fixtures.negative;

public class BadArguments {
    public static int add(int a, int b) {
        return a + b;
    }

    public int broken() {
        return add(1);
    }
}
