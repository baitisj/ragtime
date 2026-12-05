package org.ragtime.radio

import org.json.JSONObject

/**
 * The desktop's rig, when Raggety sits at a desktop Ragtime (its snapshot's "rig";
 * docs/ANDROID.md, "The desk"). Raggety on its own modem has none.
 */
internal data class RigState(val dial: Long = 0, val band: String = "", val canTune: Boolean = false,
    val hasTuner: Boolean = false, val tunerRefusal: String = "", val receiveOnly: Boolean = false, val receiveOnlyWhy: String = "",
    val swrTripped: Boolean = false, val swrTrip: String = "", val autoAlc: Boolean = false) {
    companion object {
        fun parse(j: JSONObject?): RigState? = j?.let {
            RigState(it.optLong("dial"),it.optString("band"),it.optBoolean("canTune"),it.optBoolean("hasTuner"),it.optString("tunerRefusal"),
                it.optBoolean("receiveOnly"),it.optString("receiveOnlyWhy"),it.optBoolean("swrTripped"),it.optString("swrTrip"),it.optBoolean("autoAlc"))
        }
    }
}
