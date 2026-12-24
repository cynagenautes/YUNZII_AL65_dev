// Two keys on one matrix row: the row is low while either of them pulls it low.
using Antmicro.Renode.Core;

namespace Antmicro.Renode.Peripherals.Miscellaneous
{
    public class AndGate : IPeripheral, IGPIOReceiver
    {
        public AndGate()
        {
            Output = new GPIO();
            Reset();
        }

        public void Reset()
        {
            inputs[0] = inputs[1] = true;
            Output.Set(true);
        }

        public void OnGPIO(int number, bool value)
        {
            inputs[number] = value;
            Output.Set(inputs[0] && inputs[1]);
        }

        public GPIO Output { get; }

        private readonly bool[] inputs = new bool[2];
    }
}
