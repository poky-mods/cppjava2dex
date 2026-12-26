package com.cj2d.fixtures.core;

public class Initialization {
    public static final int STATIC_CONST = 100;
    private static int staticCounter;

    static {
        staticCounter = STATIC_CONST + 1;
    }

    private final int id;
    private int value = 10;

    {
        value += 5;
    }

    public Initialization(int id) {
        this();
        this.id = id;
    }

    public Initialization() {
        this.id = -1;
    }

    public int snapshot() {
        return id * 1000 + value + staticCounter;
    }

    public static int staticSnapshot() {
        return staticCounter;
    }
}
