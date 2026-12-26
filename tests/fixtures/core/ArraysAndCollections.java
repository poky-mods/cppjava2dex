package com.cj2d.fixtures.core;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

public class ArraysAndCollections {
    public static int sum(int[] values) {
        int sum = 0;
        for (int v : values) {
            sum += v;
        }
        return sum;
    }

    public static String[][] grid(int rows, int cols) {
        String[][] result = new String[rows][cols];
        for (int r = 0; r < rows; r++) {
            for (int c = 0; c < cols; c++) {
                result[r][c] = r + ":" + c;
            }
        }
        return result;
    }

    public static Map<String, List<Integer>> index(int[] values) {
        Map<String, List<Integer>> map = new HashMap<String, List<Integer>>();
        List<Integer> evens = new ArrayList<Integer>();
        List<Integer> odds = new ArrayList<Integer>();
        for (int v : values) {
            if (v % 2 == 0) {
                evens.add(v);
            } else {
                odds.add(v);
            }
        }
        map.put("even", evens);
        map.put("odd", odds);
        return map;
    }
}
