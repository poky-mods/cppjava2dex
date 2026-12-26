package com.cj2d.fixtures.core;

public class AccessModifiers {
    public int pub;
    protected int prot;
    int pkg;
    private int priv;

    public AccessModifiers(int pub, int prot, int pkg, int priv) {
        this.pub = pub;
        this.prot = prot;
        this.pkg = pkg;
        this.priv = priv;
    }

    public int total() {
        return pub + prot + pkg + priv;
    }

    private static int secret(int x) {
        return x * 3;
    }

    protected static int family(int x) {
        return secret(x) + 1;
    }

    static int packageOnly(int x) {
        return x + 2;
    }

    public static int compute(int x) {
        return secret(x) + family(x) + packageOnly(x);
    }
}
