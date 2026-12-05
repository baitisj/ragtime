package org.ragtime.radio

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** The desktop's rig as a seated phone reads it from the snapshot (docs/ANDROID.md, "The desk"). */
class RigStateTest {
    @Test fun noRigOnItsOwnModem() {
        assertNull(RigState.parse(null))
    }

    @Test fun readsTheDesktopsRig() {
        val rig = RigState.parse(JSONObject("""{"dial":14105000,"band":"20 m","canTune":true,"hasTuner":true,
            "tunerRefusal":"Not while transmitting","receiveOnly":false,"receiveOnlyWhy":"","swrTripped":false,
            "swrTrip":"","swr":1.3,"autoAlc":true,"txLevel":-6.0}"""))!!
        assertEquals(14105000L, rig.dial)
        assertEquals("20 m", rig.band)
        assertTrue(rig.hasTuner)
        assertEquals("Not while transmitting", rig.tunerRefusal)
        assertFalse(rig.receiveOnly)
        assertTrue(rig.autoAlc)
    }

    @Test fun anOlderDesktopWithNoTunerFields() {
        val rig = RigState.parse(JSONObject("""{"dial":7110000,"band":"40 m","canTune":true}"""))!!
        assertFalse(rig.hasTuner)
        assertEquals("", rig.tunerRefusal)
    }
}
