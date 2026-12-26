package com.cj2d.fixtures.negative;

public class TypeMismatch {
    public int broken() {
        int value = "not-an-int";
        return value;
    }
}
