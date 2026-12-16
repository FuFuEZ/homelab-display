//go:build !windows && !linux

package main

func newAudioBackend() audioBackend { return newSonarClient() }
