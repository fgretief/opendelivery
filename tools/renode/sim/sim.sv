// Copyright (c) 2026 by Francois Retief
// Authors: Francois Retief
//
// Renode is the AXI manager. odl_regs is the subordinate. The socket plusargs
// are RENODE_RECEIVER_PORT, RENODE_SENDER_PORT and RENODE_ADDRESS.

`timescale 1ns / 1ps

import renode_pkg::renode_runtime;

module sim;
  parameter int ClockPeriod = 100;

  logic clk = 1;

  renode_runtime runtime = new(1, 0);
  renode #(
      .RenodeToCosimCount(1),
      .CosimToRenodeCount(0)
  ) renode (
      .runtime(runtime),
      .clk(clk),
      .renode_inputs('0),
      .renode_outputs()
  );

  renode_axi_if #(
      .AddressWidth(32),
      .DataWidth(32)
  ) axi (clk);
  renode_axi_manager renode_axi_manager (
      .runtime(runtime),
      .bus(axi)
  );

  // The manager samples bid and bresp on a read response. Hold both at a
  // matching OKAY response so that sample stays a successful read.
  assign axi.bid   = '0;
  assign axi.rid   = '0;
  assign axi.rlast = axi.rvalid;

  odl_regs regs (
      .Clk_Clk(clk),
      .Clk_Reset(~axi.areset_n),
      .S_Axi_AwAddr(axi.awaddr),
      .S_Axi_AwValid(axi.awvalid),
      .S_Axi_AwReady(axi.awready),
      .S_Axi_WData(axi.wdata),
      .S_Axi_WStrb(axi.wstrb),
      .S_Axi_WValid(axi.wvalid),
      .S_Axi_WReady(axi.wready),
      .S_Axi_BResp(axi.bresp),
      .S_Axi_BValid(axi.bvalid),
      .S_Axi_BReady(axi.bready),
      .S_Axi_ArAddr(axi.araddr),
      .S_Axi_ArValid(axi.arvalid),
      .S_Axi_ArReady(axi.arready),
      .S_Axi_RData(axi.rdata),
      .S_Axi_RResp(axi.rresp),
      .S_Axi_RValid(axi.rvalid),
      .S_Axi_RReady(axi.rready)
  );

  initial begin
    runtime.connect_plus_args();
    renode.reset();
  end

  always @(posedge clk) begin
    renode.receive_and_handle_message();
    if (!runtime.is_connected()) $finish;
  end

  always #(ClockPeriod / 2) clk = ~clk;
endmodule
