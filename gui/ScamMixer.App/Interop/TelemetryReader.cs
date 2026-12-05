using System.IO;
using System.IO.MemoryMappedFiles;
using System.Runtime.InteropServices;

namespace ScamMixer.App.Interop;

public sealed unsafe class TelemetryReader : IDisposable
{
    private const string ShmName = @"Local\ScamMixerTelemetry_v1";
    private MemoryMappedFile? _mmf;
    private MemoryMappedViewAccessor? _accessor;
    private byte* _viewPtr;
    private bool _pointerAcquired;
    private ulong _lastSequence = ulong.MaxValue;
    private readonly int _structSize = Marshal.SizeOf<EngineNative.SmTelemetrySnapshotRaw>();

    public bool TryRead(nint engineHandle, out EngineNative.SmTelemetrySnapshotRaw snapshot)
    {
        if (TryReadFromShm(out snapshot, out bool sequenceMatchedCached))
        {
            return true;
        }
        if (sequenceMatchedCached)
        {
            return false;
        }
        if (engineHandle != nint.Zero && EngineNative.SmEngine_ReadTelemetryRaw(engineHandle, out snapshot) != 0)
        {
            if (snapshot.Sequence == _lastSequence)
            {
                return false;
            }
            _lastSequence = snapshot.Sequence;
            return true;
        }
        snapshot = default;
        return false;
    }

    private bool TryReadFromShm(out EngineNative.SmTelemetrySnapshotRaw snapshot, out bool sequenceMatchedCached)
    {
        snapshot = default;
        sequenceMatchedCached = false;
        try
        {
            if (_accessor is null)
            {
                _mmf = MemoryMappedFile.OpenExisting(ShmName, MemoryMappedFileRights.Read);
                _accessor = _mmf.CreateViewAccessor(0, _structSize, MemoryMappedFileAccess.Read);
                byte* ptr = null;
                _accessor.SafeMemoryMappedViewHandle.AcquirePointer(ref ptr);
                _pointerAcquired = true;
                _viewPtr = ptr + _accessor.PointerOffset;
            }

            var src = (EngineNative.SmTelemetrySnapshotRaw*)_viewPtr;
            if (src is null)
            {
                return false;
            }

            for (int attempt = 0; attempt < 5; attempt++)
            {
                ulong seq1 = Volatile.Read(ref src->Sequence);
                if ((seq1 & 1UL) != 0)
                {
                    continue;
                }
                if (seq1 == _lastSequence)
                {
                    sequenceMatchedCached = true;
                    return false;
                }

                snapshot = *src;
                Thread.MemoryBarrier();
                ulong seq2 = Volatile.Read(ref src->Sequence);
                if (seq1 == seq2)
                {
                    if (snapshot.Version != 1)
                    {
                        return false;
                    }
                    _lastSequence = seq1;
                    return true;
                }
            }
        }
        catch (FileNotFoundException)
        {
            // Engine hasn't created SHM yet
        }
        catch
        {
            DisposeShm();
        }
        return false;
    }

    private void DisposeShm()
    {
        if (_pointerAcquired && _accessor is not null)
        {
            _accessor.SafeMemoryMappedViewHandle.ReleasePointer();
            _pointerAcquired = false;
        }
        _viewPtr = null;
        _accessor?.Dispose();
        _accessor = null;
        _mmf?.Dispose();
        _mmf = null;
    }

    public void Dispose()
    {
        DisposeShm();
    }
}
