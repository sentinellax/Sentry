package com.cover.reader.model

import java.util.regex.Pattern

object NaturalOrderComparator : Comparator<String> {

    private val NUMERIC_CHUNK_PATTERN = Pattern.compile("(\\d+(\\.\\d+)?)")

    override fun compare(s1: String?, s2: String?): Int {
        if (s1 == null || s2 == null) return (s1 ?: "").compareTo(s2 ?: "")

        val matcher1 = NUMERIC_CHUNK_PATTERN.matcher(s1)
        val matcher2 = NUMERIC_CHUNK_PATTERN.matcher(s2)

        var pos1 = 0
        var pos2 = 0

        while (matcher1.find() && matcher2.find()) {
            val textChunk1 = s1.substring(pos1, matcher1.start())
            val textChunk2 = s2.substring(pos2, matcher2.start())

            val textComp = textChunk1.compareTo(textChunk2, ignoreCase = true)
            if (textComp != 0) return textComp

            val numStr1 = matcher1.group(1) ?: "0"
            val numStr2 = matcher2.group(1) ?: "0"

            val num1 = numStr1.toDoubleOrNull() ?: 0.0
            val num2 = numStr2.toDoubleOrNull() ?: 0.0

            val numComp = num1.compareTo(num2)
            if (numComp != 0) return numComp

            pos1 = matcher1.end()
            pos2 = matcher2.end()
        }

        // Compare remaining text
        val rest1 = s1.substring(pos1)
        val rest2 = s2.substring(pos2)
        return rest1.compareTo(rest2, ignoreCase = true)
    }
}
