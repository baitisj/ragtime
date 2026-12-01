plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
    id("org.jetbrains.kotlin.plugin.compose")
}
android {
    namespace = "org.ragtime.radio"
    // What Google Play asks of a new app since 2026-08-31: Android 16.
    compileSdk = 36
    ndkVersion = "28.2.13676358"
    defaultConfig {
        applicationId = "org.ragtime.radio"
        minSdk = 26
        targetSdk = 36
        // Raise versionCode with every APK handed to anyone; the notes for a
        // version are docs/ANDROID_RELEASE_NOTES.md, shown in About.
        versionCode = 3
        versionName = "0.2.0"
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
        ndk { abiFilters += "arm64-v8a" }
        // libsotto for voice messages, beside the JNI library.
        externalNativeBuild { cmake { targets += listOf("ragtime_jni", "ragtime_sotto") } }
    }
    externalNativeBuild { cmake { path = file("src/main/cpp/CMakeLists.txt"); version = "3.22.1" } }
    // Shared builds say what they are: raggety-0.2.0-b3-debug.apk.
    // The archive name must come after defaultConfig's version.
    base.archivesName.set("raggety-${defaultConfig.versionName}-b${defaultConfig.versionCode}")
    buildFeatures { compose = true; buildConfig = true }
    compileOptions { sourceCompatibility = JavaVersion.VERSION_17; targetCompatibility = JavaVersion.VERSION_17 }
    kotlinOptions { jvmTarget = "17" }
}
// The notices the app shows (About > Open source licences, Privacy) come
// from the repository's own files, so the app cannot drift from them:
// Ragtime's LICENSE, docs/ANDROID_PRIVACY.md, docs/ANDROID_RELEASE_NOTES.md
// and the Cool-chic port's notices. The Apache text and OpenJPEG's are checked-in assets.
val noticeAssets = layout.buildDirectory.dir("generated/notices")
val copyNotices by tasks.registering(Copy::class) {
    from(rootProject.file("../LICENSE")) { into("licenses"); rename { "ragtime-mit.txt" } }
    // The Cool-chic port's notices (Orange, BSD-3; the SOAP optimiser, MIT).
    from(rootProject.file("../image/src/coolchic/LICENSE.txt")) { into("licenses"); rename { "coolchic-bsd-3.txt" } }
    from(rootProject.file("../image/src/coolchic/LICENSE-SOAP.txt")) { into("licenses"); rename { "soap-mit.txt" } }
    from(rootProject.file("../docs/ANDROID_PRIVACY.md")) { rename { "privacy.md" } }
    from(rootProject.file("../docs/ANDROID_RELEASE_NOTES.md")) { rename { "release-notes.md" } }
    into(noticeAssets)
}
android.sourceSets["main"].assets.srcDir(noticeAssets.get().asFile)
tasks.named("preBuild") { dependsOn(copyNotices) }

dependencies {
    implementation(platform("androidx.compose:compose-bom:2024.10.01"))
    implementation("androidx.compose.material3:material3")
    implementation("androidx.compose.material:material-icons-core")
    implementation("androidx.activity:activity-compose:1.9.3")
    implementation("androidx.lifecycle:lifecycle-viewmodel-ktx:2.8.7")
    implementation("androidx.lifecycle:lifecycle-viewmodel-compose:2.8.7")
    implementation("androidx.lifecycle:lifecycle-runtime-compose:2.8.7")
    // The + menu's Camera: one still, through CameraX (Apache 2.0).
    implementation("androidx.camera:camera-core:1.4.0")
    implementation("androidx.camera:camera-camera2:1.4.0")
    implementation("androidx.camera:camera-lifecycle:1.4.0")
    implementation("androidx.camera:camera-view:1.4.0")
    testImplementation("junit:junit:4.13.2")
    // org.json for the JVM's tests: android.jar's is only stubs there (SeatWireTest).
    testImplementation("org.json:json:20240303")
    androidTestImplementation(platform("androidx.compose:compose-bom:2024.10.01"))
    androidTestImplementation("androidx.compose.ui:ui-test-junit4")
    // Compose's older transitive Espresso uses InputManager.getInstance,
    // removed on API 37. Keep the fixed input injector explicit.
    androidTestImplementation("androidx.test.espresso:espresso-core:3.7.0")
    androidTestImplementation("androidx.test:runner:1.6.2")
    androidTestImplementation("androidx.test.ext:junit:1.2.1")
}
