package com.cj2d.fixtures.core;

public enum Color {
    RED("r", 1),
    GREEN("g", 2),
    BLUE("b", 3);

    private final String code;
    private final int index;

    Color(String code, int index) {
        this.code = code;
        this.index = index;
    }

    public String code() {
        return code;
    }

    public int index() {
        return index;
    }

    public static Color fromCode(String code) {
        for (Color c : values()) {
            if (c.code.equals(code)) {
                return c;
            }
        }
        throw new IllegalArgumentException(code);
    }
}
