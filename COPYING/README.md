# Houston YIN tuner licence and acknowledgements

[Community code licence and earlier grants](COMMUNITY.md)

## Existing Terms and Credits

SPDX-License-Identifier: GPL-2.0-or-later

Trinity Labs licenses its original code in this repository under the GNU General Public License as published by the Free Software Foundation, either version 2 or (at your option) any later version. It is distributed without warranty. File-specific notices apply to the material they identify. Third-party code, linked libraries, artwork, recordings, models and prebuilt components retain their respective terms. [Full GPL version 2](GPL-2.0.txt)

## Dependencies and credits

Pitch detection follows the YIN method of Alain de Cheveigné and Hideki Kawahara. [Algorithm and paper](../README.md#detection-and-display)

Yuji Hirose wrote cpp-httplib, the MIT-licensed HTTP library used by the service. JACK provides the audio connection. [cpp-httplib notice](cpp-httplib.txt)

Raw Material Software and the JUCE contributors supply the native audio framework. Artemis OS 1.1.2 builds the tuner with the pinned JUCE 7.0.12 checkout at src/juce. Keep the upstream module and third-party notices with the build. See [JUCE 7.0.12 notices](https://github.com/juce-framework/JUCE/blob/7.0.12/LICENSE.md).
