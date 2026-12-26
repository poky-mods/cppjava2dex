package com.cj2d.fixtures.j7;

import java.io.Closeable;
import java.io.IOException;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.TreeMap;

public class Java7Features {
    public static class CloseableResource implements Closeable {
        private final StringBuilder log;

        public CloseableResource(StringBuilder log) {
            this.log = log;
        }

        public void write(String s) {
            log.append(s);
        }

        @Override
        public void close() throws IOException {
            log.append("|closed");
        }
    }

    public static String run() {
        List<String> items = new ArrayList<>();
        Map<String, Integer> counts = new TreeMap<>();
        int binary = 0b1010_0101;
        long big = 1_000_000L;
        items.add("alpha");
        items.add("beta");
        counts.put("a", 1);
        counts.put("b", 2);

        StringBuilder log = new StringBuilder();
        try (CloseableResource resource = new CloseableResource(log)) {
            resource.write("body");
        } catch (IOException e) {
            log.append("|io-error");
        }

        String mode;
        switch (items.get(0)) {
            case "alpha":
                mode = "A";
                break;
            case "beta":
                mode = "B";
                break;
            default:
                mode = "?";
        }

        try {
            throw new IllegalStateException("multi");
        } catch (IllegalStateException | IllegalArgumentException e) {
            log.append('|').append(e.getMessage());
        }

        return log + ":" + mode + ":" + binary + ":" + big + ":" + counts.size();
    }

    public static void main(String[] args) {
        System.out.println(run());
    }
}
