static class RoundTripEntry
{
    static int Main(string[] args)
    {
        if (args is ["--roundtrip", var matrix])
        {
            ConfigRoundTrip.Run(matrix);
            return 0;
        }
        Console.Error.WriteLine("Usage: SRConfig.RoundTrip --roundtrip <matrixDir>");
        return 2;
    }
}
