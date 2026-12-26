package com.cj2d.fixtures.core;

import java.io.IOException;

public class ControlFlow {
    public static String run() {
        StringBuilder sb = new StringBuilder();
        int total = 0;
        for (int i = 0; i < 10; i++) {
            if ((i & 1) == 0) {
                total += i;
            } else {
                total -= i;
            }
        }
        int whileCount = 0;
        while (whileCount < 3) {
            whileCount++;
        }
        int doCount = 0;
        do {
            doCount++;
        } while (doCount < 2);

        String branch;
        switch (whileCount) {
            case 1:
                branch = "one";
                break;
            case 2:
                branch = "two";
                break;
            case 3:
                branch = "three";
                break;
            default:
                branch = "other";
        }

        try {
            int q = 12 / 2;
            if (q < 0) {
                throw new IOException("negative");
            }
            sb.append("try:").append(q).append(';');
        } catch (ArithmeticException e) {
            sb.append("arith;");
        } catch (IOException e) {
            sb.append("io;");
        } finally {
            sb.append("finally;");
        }

        Object value = "text";
        String kind = value instanceof String ? ((String) value).toUpperCase() : "none";
        sb.append("total=").append(total)
          .append(",do=").append(doCount)
          .append(",branch=").append(branch)
          .append(",kind=").append(kind);
        return sb.toString();
    }

    public static void main(String[] args) {
        System.out.println(run());
    }
}
