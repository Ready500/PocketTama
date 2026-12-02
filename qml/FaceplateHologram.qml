import QtQuick 2.6
import QtSensors 5.0

Item {
    id: hologram
    property Item artwork
    property real tiltX: 0
    property real tiltY: 0
    property bool hasReading: false

    function updateTilt(x, y) {
        if (!isFinite(x) || !isFinite(y)) return
        tiltX = Math.max(-1, Math.min(1, x / 50))
        tiltY = Math.max(-1, Math.min(1, y / 50))
        hasReading = true
    }

    Behavior on tiltX { NumberAnimation { duration: 85 } }
    Behavior on tiltY { NumberAnimation { duration: 85 } }

    RotationSensor {
        id: rotation
        active: true
        dataRate: 25
        onReadingChanged: if (reading) hologram.updateTilt(reading.y, reading.x)
    }
    TiltSensor {
        active: !rotation.active
        dataRate: 25
        onReadingChanged: if (reading) hologram.updateTilt(reading.yRotation, reading.xRotation)
    }

    ShaderEffect {
        anchors.fill: parent
        visible: hologram.hasReading && hologram.artwork !== null
        property Item artwork: hologram.artwork
        property vector2d tilt: Qt.vector2d(hologram.tiltX, hologram.tiltY)

        // Add a soft reflection using the faceplate's alpha as a mask.
        fragmentShader: "
            varying highp vec2 qt_TexCoord0;
            uniform sampler2D artwork;
            uniform highp vec2 tilt;
            uniform lowp float qt_Opacity;
            void main() {
                highp vec2 uv = qt_TexCoord0;
                lowp float mask = texture2D(artwork, uv).a;
                highp float across = uv.x * 0.72 + uv.y * 0.28;
                highp float position = 0.49 + tilt.x * 0.42 + tilt.y * 0.16;
                highp float distanceToBand = across - position;
                lowp float shine = exp(-distanceToBand * distanceToBand * 58.0);
                highp float hue = across * 4.0 - tilt.x * 1.6 + tilt.y * 0.9;
                lowp vec3 spectrum = 0.57 + 0.35 *
                    cos(hue + vec3(0.0, 2.0944, 4.1888));
                lowp float alpha = mask * shine * 0.13 * qt_Opacity;
                gl_FragColor = vec4(mix(vec3(1.0), spectrum, 0.68) * alpha, alpha);
            }"
    }
}
