using System.IO;
using System.IO.MemoryMappedFiles;
using System.Runtime.InteropServices;

namespace ScamMixer.App.Interop;

public sealed class TelemetryReader : IDisposable
{
    private const string ShmName = @"Local\ScamMixerTelemetry_v1";
    private MemoryMappedFile? _mmf;
    private MemoryMappedViewAccessor? _accessor;
    private readonly int _structSize = Marshal.SizeOf<EngineNative.SmTelemetrySnapshot>();
    private readonly byte[] _rawBuffer;

    public TelemetryReader()
    {
        _rawBuffer = new byte[_structSize];
    }

    public bool TryRead(nint engineHandle, out EngineNative.SmTelemetrySnapshot snapshot)
    {
        if (TryReadFromShm(out snapshot))
        {
            return true;
        }
        if (engineHandle != nint.Zero && EngineNative.SmEngine_ReadTelemetry(engineHandle, out snapshot) != 0)
        {
            return true;
        }
        snapshot = default;
        return false;
    }

    private bool TryReadFromShm(out EngineNative.SmTelemetrySnapshot snapshot)
    {
        snapshot = default;
        try
        {
            if (_accessor is null)
            {
                _mmf = MemoryMappedFile.OpenExisting(ShmName, MemoryMappedFileRights.Read);
                _accessor = _mmf.CreateViewAccessor(0, _structSize, MemoryMappedFileAccess.Read);
            }

            for (int attempt = 0; attempt < 5; attempt++)
            {
                ulong seq1 = _accessor.ReadUInt64(8); // offsetof(SmTelemetrySnapshot, sequence)
                if ((seq1 & 1UL) != 0) continue;

                _accessor.ReadArray(0, _rawBuffer, 0, _structSize);
                Thread.MemoryBarrier();
                ulong seq2 = _accessor.ReadUInt64(8);
                if (seq1 == seq2)
                {
                    GCHandle handle = GCHandle.Alloc(_rawBuffer, GCHandleType.Pinned);
                    try
                    {
                        snapshot = Marshal.PtrToStructure<EngineNative.SmTelemetrySnapshot>(handle.AddrOfPinnedObject());
                        return snapshot.Version == 1;
                    }
                    finally
                    {
                        handle.Free();
                    }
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
