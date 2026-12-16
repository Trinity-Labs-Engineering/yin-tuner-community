#!/usr/bin/env python3
"""Small JACK tone and white-noise source for testing Houston Tuner."""

import math
import sys
import tkinter as tk

try:
    import jack
    import numpy as np
except ImportError as exc:
    sys.exit("Install the Python JACK client and NumPy first (Arch: python-jack-client python-numpy): " + str(exc))


NOTE_NAMES = ("C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B")


def note_for_frequency(frequency):
    midi = round(69 + 12 * math.log2(frequency / 440.0))
    target = 440.0 * (2.0 ** ((midi - 69) / 12.0))
    cents = 1200.0 * math.log2(frequency / target)
    return f"{NOTE_NAMES[midi % 12]}{midi // 12 - 1} {cents:+.0f} cents"


class ToneApp:
    def __init__(self, root):
        self.root = root
        self.root.title("Houston Tuner Tone Test")
        self.min_frequency = 20.0
        self.max_frequency = 20000.0
        self.frequency = 82.41
        self.volume_db = -14.0
        self.amplitude = 10.0 ** (self.volume_db / 20.0)
        self.sweep_enabled = False
        self.sweep_period = 10.0
        self.sweep_position = 0.0
        self.phase = 0.0
        self.enabled = False
        self.output_mode = "tone"

        try:
            self.client = jack.Client("tone_test")
            self.output = self.client.outports.register("out")
            self.client.set_process_callback(self.process)
            self.client.activate()
        except jack.JackError as exc:
            sys.exit(f"Could not connect to JACK: {exc}\nStart JACK/QjackCtl and try again.")

        tk.Label(root, text="Frequency (Hz)", font=("sans", 14)).pack(pady=(14, 0))
        self.scale = tk.Scale(root, from_=self.min_frequency, to=self.max_frequency, resolution=0.01,
                              orient=tk.HORIZONTAL, length=440, showvalue=False,
                              command=self.set_frequency)
        self.scale.set(self.frequency)
        self.scale.pack(padx=18)

        self.value_label = tk.Label(root, font=("monospace", 22))
        self.value_label.pack(pady=8)
        self.note_label = tk.Label(root, font=("monospace", 18))
        self.note_label.pack(pady=(0, 12))

        self.mode_var = tk.StringVar(value=self.output_mode)
        mode_frame = tk.Frame(root)
        mode_frame.pack(pady=(0, 8))
        tk.Label(mode_frame, text="Output: ").pack(side=tk.LEFT)
        tk.Radiobutton(mode_frame, text="Tone", variable=self.mode_var,
                       value="tone", command=self.set_output_mode).pack(side=tk.LEFT)
        tk.Radiobutton(mode_frame, text="White noise", variable=self.mode_var,
                       value="white_noise", command=self.set_output_mode).pack(side=tk.LEFT)

        tk.Label(root, text="Output volume (dB)", font=("sans", 12)).pack()
        self.volume_scale = tk.Scale(root, from_=-60, to=0, resolution=0.1,
                                     orient=tk.HORIZONTAL, length=440, showvalue=False,
                                     command=self.set_volume)
        self.volume_scale.set(self.volume_db)
        self.volume_scale.pack(padx=18)
        self.volume_label = tk.Label(root, font=("monospace", 14))
        self.volume_label.pack(pady=(0, 8))
        self.set_volume(self.volume_db)

        self.sweep_var = tk.BooleanVar(value=False)
        self.sweep_check = tk.Checkbutton(root, text="Sweep 20–20000 Hz continuously",
                                          variable=self.sweep_var,
                                          command=self.toggle_sweep)
        self.sweep_check.pack()

        tk.Label(root, text="Sweep period (seconds, low → high → low)").pack()
        self.period_scale = tk.Scale(root, from_=1, to=60, resolution=0.1,
                                     orient=tk.HORIZONTAL, length=440, showvalue=False,
                                     command=self.set_sweep_period)
        self.period_scale.set(self.sweep_period)
        self.period_scale.pack(padx=18)
        self.period_label = tk.Label(root, font=("monospace", 14))
        self.period_label.pack(pady=(0, 8))
        self.set_sweep_period(self.sweep_period)

        self.toggle = tk.Button(root, text="Start tone", width=18,
                                command=self.toggle_tone)
        self.toggle.pack(pady=(0, 8))
        tk.Label(root, text="JACK output: tone_test:out\nConnect it to houston_tuner:signal_in in QjackCtl").pack(pady=(0, 14))

        self.refresh_labels()
        root.protocol("WM_DELETE_WINDOW", self.close)

    def set_frequency(self, value):
        self.frequency = max(1.0, float(value))
        self.refresh_labels()

    def set_output_mode(self):
        self.output_mode = self.mode_var.get()
        tone_enabled = self.output_mode == "tone"
        tone_state = tk.NORMAL if tone_enabled else tk.DISABLED
        self.scale.config(state=tone_state if not self.sweep_enabled else tk.DISABLED)
        self.sweep_check.config(state=tone_state)
        self.period_scale.config(state=tone_state)
        self.toggle.config(text=("Stop tone" if self.enabled else "Start tone")
                           if tone_enabled else
                           ("Stop white noise" if self.enabled else "Start white noise"))
        self.refresh_labels()

    def set_volume(self, value):
        self.volume_db = min(0.0, max(-60.0, float(value)))
        self.amplitude = 10.0 ** (self.volume_db / 20.0)
        self.volume_label.config(text=f"{self.volume_db:+.1f} dB")

    def set_sweep_period(self, value):
        self.sweep_period = max(0.1, float(value))
        self.period_label.config(text=f"{self.sweep_period:.1f} s per complete sweep")

    def toggle_sweep(self):
        self.sweep_enabled = self.sweep_var.get()
        self.sweep_position = 0.0
        self.scale.config(state=tk.DISABLED if self.sweep_enabled else tk.NORMAL)
        self.refresh_labels()

    def refresh_labels(self):
        if self.output_mode == "white_noise":
            self.value_label.config(text="White noise")
            self.note_label.config(text="Broadband signal")
        elif self.sweep_enabled:
            self.value_label.config(text=f"{self.min_frequency:.2f}–{self.max_frequency:.2f} Hz sweep")
            self.note_label.config(text="Sweep mode")
        else:
            self.value_label.config(text=f"{self.frequency:.2f} Hz")
            self.note_label.config(text=note_for_frequency(self.frequency))

    def toggle_tone(self):
        self.enabled = not self.enabled
        if self.output_mode == "white_noise":
            self.toggle.config(text="Stop white noise" if self.enabled else "Start white noise")
        else:
            self.toggle.config(text="Stop tone" if self.enabled else "Start tone")

    def process(self, frames):
        out = self.output.get_array()
        if not self.enabled:
            out[:frames] = 0.0
            return
        if self.output_mode == "white_noise":
            # Generate independent, zero-mean samples at the selected volume.
            out[:frames] = (np.random.uniform(-1.0, 1.0, frames) * self.amplitude).astype(np.float32)
            return

        indices = np.arange(frames, dtype=np.float32)
        if self.sweep_enabled:
            # One period is a triangle sweep: minimum -> maximum -> minimum.
            position_step = 1.0 / (self.sweep_period * self.client.samplerate)
            positions = (self.sweep_position + position_step * indices) % 1.0
            triangle = 1.0 - np.abs(2.0 * positions - 1.0)
            frequencies = self.min_frequency + (self.max_frequency - self.min_frequency) * triangle
            steps = 2.0 * math.pi * frequencies / self.client.samplerate
            phase_offsets = np.concatenate(([0.0], np.cumsum(steps[:-1])))
            out[:frames] = (np.sin(self.phase + phase_offsets) * self.amplitude).astype(np.float32)
            self.phase = (self.phase + float(np.sum(steps))) % (2.0 * math.pi)
            self.sweep_position = (self.sweep_position + position_step * frames) % 1.0
        else:
            step = 2.0 * math.pi * self.frequency / self.client.samplerate
            out[:frames] = (np.sin(self.phase + step * indices) * self.amplitude).astype(np.float32)
            self.phase = (self.phase + step * frames) % (2.0 * math.pi)

    def close(self):
        self.client.deactivate()
        self.client.close()
        self.root.destroy()


if __name__ == "__main__":
    window = tk.Tk()
    ToneApp(window)
    window.mainloop()
