package org.ragtime.radio

import org.junit.Assert.assertEquals
import org.junit.Test

class VoiceTest {
    @Test fun ratesAreTheDesktopDecksCodecs() {
        assertEquals(listOf(2, 3, 4, 5), VoiceRates.ALL.map { it.first })
        assertEquals("600", VoiceRates.label(4))
        assertEquals("2400", VoiceRates.label(9))
    }
    @Test fun clockReadsMinutesAndSeconds() {
        assertEquals("0:00", VoiceRates.clock(0.0))
        assertEquals("0:07", VoiceRates.clock(7.9))
        assertEquals("1:30", VoiceRates.clock(90.2))
        assertEquals("5:00", VoiceRates.clock(VoiceRecorder.MAX_SECONDS.toDouble()))
    }
}
